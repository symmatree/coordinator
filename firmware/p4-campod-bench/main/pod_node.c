#include "pod_node.h"

#include <stdlib.h>
#include <string.h>

#include "canard.h"
#include "dronecan_msgs.h"

static pod_node_config_t s_c;
static CanardInstance s_ins;
static uint8_t s_pool[4096];
static uint64_t s_next_status, s_next_cleanup;
static bool s_restart;
static uint64_t s_restart_at;

// Asking for a node ID: the 16-byte unique ID goes out in three messages, each after the allocator
// has echoed what it has (uavcan.protocol.dynamic_node_id.Allocation).
static uint64_t s_ask_at;
static unsigned s_ask_from;

uint8_t pod_node_id(void)
{
    return canardGetLocalNodeID(&s_ins);
}

static uint64_t later(uint32_t least_ms, uint32_t spread_ms)
{
    return s_c.now_us() + 1000ull * (least_ms + (uint32_t)rand() % spread_ms);
}

static void ask_for_id(void)
{
    s_ask_at = later(600, 400);
    uint8_t p[7];
    unsigned n = 16 - s_ask_from;
    n = n > 6 ? 6 : n;
    p[0] = s_ask_from == 0 ? 1 : 0;  // any ID will do; the first part
    memcpy(p + 1, s_c.unique_id + s_ask_from, n);
    static uint8_t tid;
    canardBroadcast(&s_ins, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE,
                    UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID, &tid, CANARD_TRANSFER_PRIORITY_LOW, p,
                    (uint16_t)(n + 1));
    s_ask_from = 0;  // until the allocator says it has this
}

static void on_allocation(CanardRxTransfer *t)
{
    struct uavcan_protocol_dynamic_node_id_Allocation m;
    s_ask_at = later(600, 400);
    s_ask_from = 0;
    if (t->source_node_id == CANARD_BROADCAST_NODE_ID ||
        uavcan_protocol_dynamic_node_id_Allocation_decode(t, &m) ||
        memcmp(m.unique_id.data, s_c.unique_id, m.unique_id.len) != 0) {
        return;  // another pod asking, or the answer to one
    }
    if (m.unique_id.len < 16) {
        s_ask_from = m.unique_id.len;
        s_ask_at = later(1, 400);
    } else {
        canardSetLocalNodeID(&s_ins, m.node_id);
    }
}

static void respond(CanardRxTransfer *t, uint64_t signature, uint8_t id, const uint8_t *data, uint32_t n)
{
    canardRequestOrRespond(&s_ins, t->source_node_id, signature, id, &t->transfer_id, t->priority,
                           CanardResponse, data, (uint16_t)n);
}

static void node_status(struct uavcan_protocol_NodeStatus *s)
{
    memset(s, 0, sizeof(*s));
    s->uptime_sec = (uint32_t)(s_c.now_us() / 1000000);
}

static void on_node_info(CanardRxTransfer *t)
{
    struct uavcan_protocol_GetNodeInfoResponse r;
    memset(&r, 0, sizeof(r));
    node_status(&r.status);
    r.software_version.major = 1;
    r.software_version.optional_field_flags = UAVCAN_PROTOCOL_SOFTWAREVERSION_OPTIONAL_FIELD_FLAG_IMAGE_CRC;
    r.software_version.image_crc = s_c.image_id;
    memcpy(r.hardware_version.unique_id, s_c.unique_id, 16);
    static const char NAME[] = "campod.p4";
    r.name.len = sizeof(NAME) - 1;
    memcpy(r.name.data, NAME, r.name.len);
    static uint8_t b[UAVCAN_PROTOCOL_GETNODEINFO_RESPONSE_MAX_SIZE];
    respond(t, UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE, UAVCAN_PROTOCOL_GETNODEINFO_ID, b,
            uavcan_protocol_GetNodeInfoResponse_encode(&r, b));
}

static void on_setting(CanardRxTransfer *t)
{
    struct uavcan_protocol_param_GetSetRequest q;
    if (uavcan_protocol_param_GetSetRequest_decode(t, &q)) {
        return;
    }
    const pod_setting_t *s = q.name.len == 0 && q.index < s_c.nsettings ? &s_c.settings[q.index] : NULL;
    for (int i = 0; q.name.len && i < s_c.nsettings; i++) {
        if (strlen(s_c.settings[i].name) == q.name.len &&
            memcmp(s_c.settings[i].name, q.name.data, q.name.len) == 0) {
            s = &s_c.settings[i];
        }
    }
    struct uavcan_protocol_param_GetSetResponse r;
    memset(&r, 0, sizeof(r));
    if (s) {
        // A value out of range is not taken; the answer says what the setting is now.
        if (q.value.union_tag == UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE &&
            q.value.integer_value >= s->min && q.value.integer_value <= s->max) {
            *s->value = (int32_t)q.value.integer_value;
        }
        r.value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE;
        r.value.integer_value = *s->value;
        r.default_value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE;
        r.default_value.integer_value = s->start;
        r.min_value.union_tag = UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_INTEGER_VALUE;
        r.min_value.integer_value = s->min;
        r.max_value.union_tag = UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_INTEGER_VALUE;
        r.max_value.integer_value = s->max;
        r.name.len = (uint8_t)strlen(s->name);
        memcpy(r.name.data, s->name, r.name.len);
    }
    static uint8_t b[UAVCAN_PROTOCOL_PARAM_GETSET_RESPONSE_MAX_SIZE];
    respond(t, UAVCAN_PROTOCOL_PARAM_GETSET_SIGNATURE, UAVCAN_PROTOCOL_PARAM_GETSET_ID, b,
            uavcan_protocol_param_GetSetResponse_encode(&r, b));
}

static void on_capture(CanardRxTransfer *t)
{
    struct campod_CaptureRequest q;
    if (campod_CaptureRequest_decode(t, &q)) {
        return;
    }
    char id[33] = "", reason[91] = "";
    memcpy(id, q.stream_id.data, q.stream_id.len);
    struct campod_CaptureResponse r;
    memset(&r, 0, sizeof(r));
    r.error = s_c.capture(q.action == CAMPOD_CAPTURE_REQUEST_START, id, reason);
    r.reason.len = (uint8_t)strlen(reason);
    memcpy(r.reason.data, reason, r.reason.len);
    static uint8_t b[CAMPOD_CAPTURE_RESPONSE_MAX_SIZE];
    respond(t, CAMPOD_CAPTURE_SIGNATURE, CAMPOD_CAPTURE_ID, b, campod_CaptureResponse_encode(&r, b));
}

static void on_restart(CanardRxTransfer *t)
{
    struct uavcan_protocol_RestartNodeRequest q;
    struct uavcan_protocol_RestartNodeResponse r = {0};
    r.ok = !uavcan_protocol_RestartNodeRequest_decode(t, &q) &&
           q.magic_number == UAVCAN_PROTOCOL_RESTARTNODE_REQUEST_MAGIC_NUMBER;
    static uint8_t b[UAVCAN_PROTOCOL_RESTARTNODE_RESPONSE_MAX_SIZE];
    respond(t, UAVCAN_PROTOCOL_RESTARTNODE_SIGNATURE, UAVCAN_PROTOCOL_RESTARTNODE_ID, b,
            uavcan_protocol_RestartNodeResponse_encode(&r, b));
    if (r.ok) {
        s_restart = true;
        s_restart_at = s_c.now_us() + 200000;  // the answer first
    }
}

// What the node listens to. It asks for an ID only while it has none.
static bool should_accept(const CanardInstance *ins, uint64_t *signature, uint16_t type,
                          CanardTransferType kind, uint8_t source)
{
    (void)source;
    if (canardGetLocalNodeID(ins) == CANARD_BROADCAST_NODE_ID) {
        *signature = UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE;
        return kind == CanardTransferTypeBroadcast && type == UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID;
    }
    if (kind == CanardTransferTypeBroadcast) {
        *signature = DRONECAN_PROTOCOL_GLOBALTIME_SIGNATURE;
        return type == DRONECAN_PROTOCOL_GLOBALTIME_ID;
    }
    if (kind != CanardTransferTypeRequest) {
        return false;
    }
    switch (type) {
    case UAVCAN_PROTOCOL_GETNODEINFO_ID: *signature = UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE; return true;
    case UAVCAN_PROTOCOL_PARAM_GETSET_ID: *signature = UAVCAN_PROTOCOL_PARAM_GETSET_SIGNATURE; return true;
    case UAVCAN_PROTOCOL_RESTARTNODE_ID: *signature = UAVCAN_PROTOCOL_RESTARTNODE_SIGNATURE; return true;
    case CAMPOD_CAPTURE_ID: *signature = CAMPOD_CAPTURE_SIGNATURE; return true;
    default: return false;
    }
}

static void on_transfer(CanardInstance *ins, CanardRxTransfer *t)
{
    (void)ins;
    if (t->transfer_type == CanardTransferTypeBroadcast) {
        if (t->data_type_id == UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID) {
            on_allocation(t);
        } else {
            struct dronecan_protocol_GlobalTime m;
            if (!dronecan_protocol_GlobalTime_decode(t, &m)) {
                s_c.time(m.timestamp.usec, t->timestamp_usec);
            }
        }
        return;
    }
    switch (t->data_type_id) {
    case UAVCAN_PROTOCOL_GETNODEINFO_ID: on_node_info(t); break;
    case UAVCAN_PROTOCOL_PARAM_GETSET_ID: on_setting(t); break;
    case UAVCAN_PROTOCOL_RESTARTNODE_ID: on_restart(t); break;
    case CAMPOD_CAPTURE_ID: on_capture(t); break;
    default: break;
    }
}

void pod_node_init(const pod_node_config_t *c)
{
    s_c = *c;
    canardInit(&s_ins, s_pool, sizeof(s_pool), on_transfer, should_accept, NULL);
    unsigned seed = 0;
    for (int i = 0; i < 16; i++) {
        seed = seed * 31 + c->unique_id[i];
    }
    srand(seed);
    s_ask_at = later(100, 400);
}

void pod_node_receive(uint32_t id, const uint8_t *data, uint8_t len, uint64_t at_us)
{
    CanardCANFrame f = {.id = id | CANARD_CAN_FRAME_EFF, .data_len = len};
    memcpy(f.data, data, len);
    canardHandleRxFrame(&s_ins, &f, at_us);
}

static void send_status(void)
{
    static uint8_t node_tid, pod_tid, b[CAMPOD_PODSTATUS_MAX_SIZE];
    struct uavcan_protocol_NodeStatus n;
    node_status(&n);
    canardBroadcast(&s_ins, UAVCAN_PROTOCOL_NODESTATUS_SIGNATURE, UAVCAN_PROTOCOL_NODESTATUS_ID, &node_tid,
                    CANARD_TRANSFER_PRIORITY_LOW, b,
                    (uint16_t)uavcan_protocol_NodeStatus_encode(&n, b));
    struct campod_PodStatus p;
    memset(&p, 0, sizeof(p));
    s_c.status(&p);
    canardBroadcast(&s_ins, CAMPOD_PODSTATUS_SIGNATURE, CAMPOD_PODSTATUS_ID, &pod_tid,
                    CANARD_TRANSFER_PRIORITY_LOW, b, (uint16_t)campod_PodStatus_encode(&p, b));
}

void pod_node_poll(void)
{
    uint64_t now = s_c.now_us();
    if (pod_node_id() == CANARD_BROADCAST_NODE_ID) {
        if (now >= s_ask_at) {
            ask_for_id();
        }
    } else if (now >= s_next_status) {
        s_next_status = now + 1000000;
        send_status();
    }
    if (now >= s_next_cleanup) {
        s_next_cleanup = now + 1000000;
        canardCleanupStaleTransfers(&s_ins, now);
    }
    for (const CanardCANFrame *f; (f = canardPeekTxQueue(&s_ins)) != NULL;) {
        if (!s_c.send(f->id & CANARD_CAN_EXT_ID_MASK, f->data, f->data_len)) {
            break;  // the controller's queue is full: the rest at the next poll
        }
        canardPopTxQueue(&s_ins);
    }
    if (s_restart && now >= s_restart_at) {
        s_c.restart();
    }
}
