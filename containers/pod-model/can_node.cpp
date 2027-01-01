#include "can_node.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

DEFINE_HANDLER_LIST_HEADS();
DEFINE_TRANSFER_OBJECT_HEADS();

namespace pod {

// Reports go out at a time of its own after the pulse, by node ID, so that pods don't talk over each other or
// the coordinator, which sends 0.4 s after it: its bridge can't take a frame in while it sends one.
static constexpr uint64_t kSecond = 1000000, kReportAt = 550000, kReportSlot = 40000;

static constexpr uint64_t kReadTimeout = kSecond;
static constexpr int kReadTries = 10;

// DroneCAN's strings: an array with a len and data.
template <typename A>
static void put(A &to, std::string_view from)
{
    to.len = (uint8_t)std::min(from.size(), sizeof(to.data));
    memcpy(to.data, from.data(), to.len);
}
template <typename A>
static std::string_view get(const A &from)
{
    return {(const char *)from.data, from.len};
}

template <typename T>
static uint16_t to_u16(T v)
{
    return (uint16_t)std::min<uint32_t>(v, UINT16_MAX);
}

CanNode::CanNode(Pod &pod, LogBuffer &log, CanPort &port) : Interface(0), pod_(pod), log_(log), port_(port)
{
    canardInit(
        &canard_, pool_, sizeof(pool_),
        [](CanardInstance *ins, CanardRxTransfer *t) { ((CanNode *)ins->user_reference)->handle_message(*t); },
        [](const CanardInstance *ins, uint64_t *signature, uint16_t type, CanardTransferType kind, uint8_t) {
            return ((CanNode *)ins->user_reference)->accept_message(type, kind, *signature);
        },
        this);
    unsigned seed = 0;
    for (uint8_t b : pod.identity().board_id) {
        seed = seed * 31 + b;
    }
    srand(seed);
    ask_at_ = later(100, 400);
}

bool CanNode::broadcast(const Canard::Transfer &t)
{
    return canardBroadcast(&canard_, t.data_type_signature, t.data_type_id, t.inout_transfer_id, t.priority, t.payload,
                           (uint16_t)t.payload_len) > 0;
}

bool CanNode::direct(uint8_t to, const Canard::Transfer &t, CanardRequestResponse kind)
{
    return canardRequestOrRespond(&canard_, to, t.data_type_signature, (uint8_t)t.data_type_id, t.inout_transfer_id,
                                  t.priority, kind, t.payload, (uint16_t)t.payload_len) > 0;
}

void CanNode::receive(uint32_t id, const uint8_t *data, uint8_t len, uint64_t at_us)
{
    CanardCANFrame f = {};
    f.id = id | CANARD_CAN_FRAME_EFF;
    f.data_len = len;
    memcpy(f.data, data, len);
    canardHandleRxFrame(&canard_, &f, at_us);
}

// ---- An ID: the 16-byte board ID goes out in three messages, each after the allocator has echoed what it
// has (uavcan.protocol.dynamic_node_id.Allocation). By hand, for a Publisher sends nothing without an ID.

uint64_t CanNode::later(uint32_t least_ms, uint32_t spread_ms)
{
    return port_.now_us() + 1000ull * (least_ms + (uint32_t)rand() % spread_ms);
}

void CanNode::ask_for_id()
{
    ask_at_ = later(600, 400);
    const unsigned n = std::min(16 - ask_from_, 6u);
    uint8_t p[7] = {(uint8_t)(ask_from_ == 0)};  // any ID will do; the first part
    memcpy(p + 1, pod_.identity().board_id + ask_from_, n);
    canardBroadcast(&canard_, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE,
                    UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID, &ask_tid_, CANARD_TRANSFER_PRIORITY_LOW, p,
                    (uint16_t)(n + 1));
    ask_from_ = 0;  // until the allocator says it has this
}

void CanNode::on_allocation(const CanardRxTransfer &t, const uavcan_protocol_dynamic_node_id_Allocation &m)
{
    if (id()) {
        return;
    }
    ask_at_ = later(600, 400);
    ask_from_ = 0;
    if (t.source_node_id == CANARD_BROADCAST_NODE_ID ||
        memcmp(m.unique_id.data, pod_.identity().board_id, m.unique_id.len) != 0) {
        return;  // another pod asking, or the answer to one
    }
    if (m.unique_id.len < 16) {
        ask_from_ = m.unique_id.len;
        ask_at_ = later(1, 400);
    } else {
        canardSetLocalNodeID(&canard_, m.node_id);
    }
}

// ---- What the coordinator sends every pod.

void CanNode::on_time(const CanardRxTransfer &t, const dronecan_protocol_GlobalTime &m)
{
    coordinator_ = t.source_node_id;
    heard_us_ = port_.now_us();
    pod_.time(m.timestamp.usec, t.timestamp_usec);
}

void CanNode::on_record(const CanardRxTransfer &, const campod_Record &m) { pod_.want(get(m.stream_id)); }

// The other pods' log lines are LogMessages too; only the coordinator's are notes.
void CanNode::on_note(const CanardRxTransfer &t, const uavcan_protocol_debug_LogMessage &m)
{
    if (coordinator_ && t.source_node_id == coordinator_) {
        pod_.note(get(m.text));
    }
}

// ---- What it asks of one.

uavcan_protocol_NodeStatus CanNode::node_status()
{
    uavcan_protocol_NodeStatus s = {};
    s.uptime_sec = (uint32_t)(port_.now_us() / kSecond);
    if (update_.on) {
        s.mode = UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE;
        s.vendor_specific_status_code = (uint16_t)(update_.at / 1024);  // KiB so far
    }
    return s;
}

void CanNode::on_info(const CanardRxTransfer &t, const uavcan_protocol_GetNodeInfoRequest &)
{
    const Identity &who = pod_.identity();
    uavcan_protocol_GetNodeInfoResponse r = {};
    r.status = node_status();
    r.software_version.major = 1;
    r.software_version.optional_field_flags = UAVCAN_PROTOCOL_SOFTWAREVERSION_OPTIONAL_FIELD_FLAG_IMAGE_CRC;
    r.software_version.image_crc = who.image_id;
    r.hardware_version.major = who.chip_major;
    r.hardware_version.minor = who.chip_minor;
    memcpy(r.hardware_version.unique_id, who.board_id, sizeof(who.board_id));
    put(r.name, who.kind);
    info_.respond(t, r);
}

void CanNode::on_setting(const CanardRxTransfer &t, const uavcan_protocol_param_GetSetRequest &q)
{
    const auto &all = pod_.settings();
    const Setting *s = q.name.len ? pod_.setting(get(q.name)) : q.index < all.size() ? all[q.index] : nullptr;
    uavcan_protocol_param_GetSetResponse r = {};
    if (s) {
        if (q.value.union_tag == UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE) {
            const int64_t v = q.value.integer_value;
            if (v >= INT32_MIN && v <= INT32_MAX) {
                pod_.set(s->name, (int32_t)v);  // if it is refused, the answer says what the setting is
            }
        }
        r.value.union_tag = r.default_value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE;
        r.min_value.union_tag = r.max_value.union_tag = UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_INTEGER_VALUE;
        r.value.integer_value = *s;
        r.default_value.integer_value = s->initial;
        r.min_value.integer_value = s->min;
        r.max_value.integer_value = s->max;
        put(r.name, s->name);
    }
    setting_.respond(t, r);
}

void CanNode::on_restart(const CanardRxTransfer &t, const uavcan_protocol_RestartNodeRequest &q)
{
    uavcan_protocol_RestartNodeResponse r = {};
    r.ok = q.magic_number == UAVCAN_PROTOCOL_RESTARTNODE_REQUEST_MAGIC_NUMBER && pod_.restart("CAN").ok();
    restart_.respond(t, r);
}

static int16_t file_error(const Result &r)
{
    switch (r.error) {
    case Result::kNone: return UAVCAN_PROTOCOL_FILE_ERROR_OK;
    case Result::kNotFound: return UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND;
    case Result::kInvalid: return UAVCAN_PROTOCOL_FILE_ERROR_INVALID_VALUE;
    default: return UAVCAN_PROTOCOL_FILE_ERROR_ACCESS_DENIED;
    }
}

void CanNode::in_background(std::function<std::function<void()>()> work)
{
    {
        std::lock_guard lock(mutex_);
        if (working_) {
            return;
        }
        working_ = true;
    }
    port_.run([this, work = std::move(work)] {
        auto after = work();
        std::lock_guard lock(mutex_);
        finished_ = std::move(after);
    });
}

// The answer needs only who asked; the rest of a transfer is gone by then.
static CanardRxTransfer reply_to(const CanardRxTransfer &t)
{
    CanardRxTransfer r = {};
    r.source_node_id = t.source_node_id;
    r.priority = t.priority;
    return r;
}

void CanNode::on_list(const CanardRxTransfer &t, const uavcan_protocol_file_GetDirectoryEntryInfoRequest &q)
{
    in_background([this, t = reply_to(t), index = q.entry_index]() -> std::function<void()> {
        std::vector<File> files;
        Result result = pod_.list(&files);
        if (result.ok() && index >= files.size()) {
            result.error = Result::kNotFound;
        }
        return [this, t, result, name = result.ok() ? files[index].name : std::string()] {
            uavcan_protocol_file_GetDirectoryEntryInfoResponse r = {};
            r.error.value = file_error(result);
            if (result.ok()) {
                r.entry_type.flags =
                    UAVCAN_PROTOCOL_FILE_ENTRYTYPE_FLAG_FILE | UAVCAN_PROTOCOL_FILE_ENTRYTYPE_FLAG_READABLE;
                put(r.entry_full_path.path, name);
            }
            list_.respond(t, r);
        };
    });
}

void CanNode::on_delete(const CanardRxTransfer &t, const uavcan_protocol_file_DeleteRequest &q)
{
    in_background([this, t = reply_to(t), name = std::string(get(q.path.path))]() -> std::function<void()> {
        const Result result = pod_.remove(name);
        return [this, t, result] {
            uavcan_protocol_file_DeleteResponse r = {};
            r.error.value = file_error(result);
            delete_.respond(t, r);
        };
    });
}

// ---- An update: one uavcan.protocol.file.Read at a time, from whoever began it.

void CanNode::on_update(const CanardRxTransfer &t, const uavcan_protocol_file_BeginFirmwareUpdateRequest &q)
{
    const std::string path(get(q.image_file_remote_path.path));
    const Result result = pod_.update_begin("CAN " + path);
    uavcan_protocol_file_BeginFirmwareUpdateResponse r = {};
    if (result.ok()) {
        update_ = {};
        update_.on = true;
        update_.source = q.source_node_id ? q.source_node_id : t.source_node_id;
        update_.path = path;
    } else {
        r.error = update_.on ? UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_IN_PROGRESS
                             : UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_INVALID_MODE;
        put(r.optional_error_message, result.why);
    }
    update_server_.respond(t, r);
}

void CanNode::poll_update(uint64_t now)
{
    if (!update_.on || (update_.asked && now < update_.asked_us + kReadTimeout)) {
        return;
    }
    if (update_.asked && ++update_.tries == kReadTries) {
        stop_update("no answer from its source");
        return;
    }
    uavcan_protocol_file_ReadRequest q = {};
    q.offset = update_.at;
    put(q.path.path, update_.path);
    update_.asked = true;
    update_.asked_us = now;
    read_.request(update_.source, q);
}

void CanNode::stop_update(const char *why)
{
    update_.on = false;
    pod_.update_abandon(why);
}

void CanNode::on_read(const CanardRxTransfer &, const uavcan_protocol_file_ReadResponse &r)
{
    if (!update_.on || !update_.asked) {
        return;
    }
    update_.asked = false;  // the next at the next poll
    update_.tries = 0;
    Result result = r.error.value ? Result{Result::kFailed, "its source could not read it"}
                                  : pod_.update_write(r.data.data, r.data.len);
    update_.at += r.data.len;
    const bool last = r.data.len < sizeof(r.data.data);
    if (result.ok() && last) {
        result = pod_.update_end();
        update_.on = !result.ok();
    }
    if (!result.ok()) {
        stop_update(result.why.c_str());
    }
}

// ---- What the pod says.

void CanNode::send_status(uint64_t now)
{
    uavcan_protocol_NodeStatus n = node_status();
    node_status_.broadcast(n);

    const Status s = pod_.status();
    campod_PodStatus p = {};
    p.doing = (uint8_t)s.doing;
    p.card_mounted = s.card_mounted;
    p.camera_streaming = s.camera_streaming;
    p.time_known = s.time_known;
    p.reserving = s.reserving;
    p.updating = s.updating;
    p.on_trial = s.on_trial;
    p.held_back = s.held_back;
    p.first_second = s.first_second;
    p.good = s.good;
    p.overwritten = to_u16(s.overwritten);
    p.never_split = to_u16(s.never_split);
    p.not_written = to_u16(s.not_written);
    p.files = to_u16(s.files);
    p.sensor_frame = s.sensor_frame;
    p.second = s.second;
    p.offset_us = s.offset_us;
    p.frame_lines = to_u16(s.frame_lines);
    p.odd_pulses = to_u16(s.odd_pulses);
    p.card_mhz = (uint8_t)s.card_mhz;
    p.card_free_mb = s.card_free_mb;
    p.slowest_write_ms = to_u16(s.slowest_write_ms);
    p.buffer_peak_percent = (uint8_t)s.buffer_peak_percent;
    p.exposure_lines = to_u16(s.exposure_lines);
    p.gain_code = to_u16(s.gain_code);
    p.i2c_errors = to_u16(s.i2c_errors);
    p.link_errors = to_u16(s.link_errors);
    p.sensor_celsius = (int8_t)s.sensor_celsius;
    p.chip_celsius = (int8_t)s.chip_celsius;
    p.reset_reason = (uint8_t)s.reset_reason;
    p.bus_errors = to_u16(s.bus_errors);
    put(p.wanted, s.wanted);
    put(p.recording, s.recording);
    put(p.why, s.why);
    status_.broadcast(p);
    send_log();

    next_status_ = now + kSecond;
    if (const uint64_t pulse = port_.last_pulse_us(); pulse && now - pulse < 3 * kSecond) {
        // The one after now that is nearest a second away.
        next_status_ = pulse + kReportAt + id() % 10 * kReportSlot;
        while (next_status_ < now + kSecond / 2) {
            next_status_ += kSecond;
        }
    }
}

// Two lines a second, in the pod's own slot. A line longer than a message goes on in the next, which starts
// with '+'.
void CanNode::send_log()
{
    for (int i = 0; i < 2; i++) {
        const auto line = log_.take_for_bus();
        if (!line) {
            return;
        }
        uavcan_protocol_debug_LogMessage m = {};
        m.level.value = UAVCAN_PROTOCOL_DEBUG_LOGLEVEL_INFO;
        put(m.source, pod_.identity().kind);
        std::string_view rest = *line;
        put(m.text, rest);
        log_out_.broadcast(m);
        for (rest.remove_prefix(m.text.len); !rest.empty(); rest.remove_prefix(m.text.len - 1)) {
            put(m.text, "+" + std::string(rest.substr(0, sizeof(m.text.data) - 1)));
            log_out_.broadcast(m);
        }
    }
}

void CanNode::poll()
{
    const uint64_t now = port_.now_us();
    if (!id()) {
        if (now >= ask_at_) {
            ask_for_id();
        }
    } else if (now >= next_status_) {
        send_status(now);
    }
    if (now >= next_cleanup_) {
        next_cleanup_ = now + kSecond;
        canardCleanupStaleTransfers(&canard_, now);
    }
    std::function<void()> finished;
    {
        std::lock_guard lock(mutex_);
        if (finished_) {
            finished = std::exchange(finished_, nullptr);
            working_ = false;
        }
    }
    if (finished) {
        finished();
    }
    poll_update(now);
    while (const CanardCANFrame *f = canardPeekTxQueue(&canard_)) {
        if (!port_.send(f->id & CANARD_CAN_EXT_ID_MASK, f->data, f->data_len)) {
            break;  // the controller's queue is full: the rest at the next poll
        }
        canardPopTxQueue(&canard_);
    }
}

}  // namespace pod
