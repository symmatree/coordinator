#include "can_node.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "heartbeat.hpp"

DEFINE_HANDLER_LIST_HEADS();
DEFINE_TRANSFER_OBJECT_HEADS();

static constexpr uint64_t kSecond = 1000000;

CanNode::CanNode(Host &host, const Identity &identity) : Interface(0), host_(host), identity_(identity)
{
    canardInit(
        &canard_, pool_, sizeof(pool_),
        [](CanardInstance *ins, CanardRxTransfer *t) { ((CanNode *)ins->user_reference)->handle_message(*t); },
        [](const CanardInstance *ins, uint64_t *signature, uint16_t type, CanardTransferType kind, uint8_t) {
            return ((CanNode *)ins->user_reference)->accept_message(type, kind, *signature);
        },
        this);
    unsigned seed = 0;
    for (uint8_t b : identity_.board_id) {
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

// ---- An address. The 16-byte board ID goes out in three messages, each after the allocator has echoed what
// it has (uavcan.protocol.dynamic_node_id.Allocation). By hand: libcanard has this only as example code, and
// the first message goes out before there is an address to send it from.

uint64_t CanNode::later(uint32_t least_ms, uint32_t spread_ms)
{
    return host_.now_us() + 1000ull * (least_ms + (uint32_t)rand() % spread_ms);
}

void CanNode::ask_for_address()
{
    ask_at_ = later(600, 400);
    const unsigned n = std::min(16 - ask_from_, 6u);
    uint8_t p[7] = {(uint8_t)(ask_from_ == 0)};  // any address will do; the first part
    memcpy(p + 1, identity_.board_id + ask_from_, n);
    canardBroadcast(&canard_, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE,
                    UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID, &ask_transfer_, CANARD_TRANSFER_PRIORITY_LOW, p,
                    (uint16_t)(n + 1));
    ask_from_ = 0;  // until the allocator says it has this
}

void CanNode::on_allocation(const CanardRxTransfer &t, const uavcan_protocol_dynamic_node_id_Allocation &m)
{
    if (address()) {
        return;
    }
    ask_at_ = later(600, 400);
    ask_from_ = 0;
    if (t.source_node_id == CANARD_BROADCAST_NODE_ID ||
        memcmp(m.unique_id.data, identity_.board_id, m.unique_id.len) != 0) {
        return;  // another pod asking, or the answer to one
    }
    if (m.unique_id.len < sizeof(identity_.board_id)) {
        ask_from_ = m.unique_id.len;
        ask_at_ = later(1, 400);
    } else {
        canardSetLocalNodeID(&canard_, m.node_id);
    }
}

// ---- What it hears and says.

void CanNode::on_time(const CanardRxTransfer &t, const dronecan_protocol_GlobalTime &m)
{
    host_.time(m.timestamp.usec, t.timestamp_usec);
}

void CanNode::on_record(const CanardRxTransfer &, const campod_Record &m)
{
    host_.record_as({(const char *)m.stream_id.data, m.stream_id.len});
}

uavcan_protocol_NodeStatus CanNode::status()
{
    uavcan_protocol_NodeStatus s = {};
    s.uptime_sec = (uint32_t)(host_.now_us() / kSecond);
    s.vendor_specific_status_code = host_.heartbeat();
    const bool ready = (s.vendor_specific_status_code & Heartbeat::kReady) == Heartbeat::kReady;
    s.health = ready ? UAVCAN_PROTOCOL_NODESTATUS_HEALTH_OK : UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING;
    return s;
}

void CanNode::on_info(const CanardRxTransfer &t, const uavcan_protocol_GetNodeInfoRequest &)
{
    static constexpr char kName[] = "campod.p4";
    uavcan_protocol_GetNodeInfoResponse r = {};
    r.status = status();
    r.software_version.optional_field_flags = UAVCAN_PROTOCOL_SOFTWAREVERSION_OPTIONAL_FIELD_FLAG_IMAGE_CRC;
    r.software_version.image_crc = identity_.image_id;
    r.hardware_version.major = identity_.chip_major;
    r.hardware_version.minor = identity_.chip_minor;
    memcpy(r.hardware_version.unique_id, identity_.board_id, sizeof(identity_.board_id));
    r.name.len = sizeof(kName) - 1;
    memcpy(r.name.data, kName, r.name.len);
    info_.respond(t, r);
}

void CanNode::poll()
{
    const uint64_t now = host_.now_us();
    if (!address()) {
        if (now >= ask_at_) {
            ask_for_address();
        }
    } else if (now >= next_status_) {
        next_status_ = now + kSecond;
        uavcan_protocol_NodeStatus s = status();
        status_out_.broadcast(s);
    }
    if (now >= next_cleanup_) {
        next_cleanup_ = now + kSecond;
        canardCleanupStaleTransfers(&canard_, now);
    }
    while (const CanardCANFrame *f = canardPeekTxQueue(&canard_)) {
        if (!host_.send(f->id & CANARD_CAN_EXT_ID_MASK, f->data, f->data_len)) {
            break;  // the controller's queue is full: the rest at the next poll
        }
        canardPopTxQueue(&canard_);
    }
}
