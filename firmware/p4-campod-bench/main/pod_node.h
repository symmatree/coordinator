// The pod on the CAN bus: a DroneCAN node. No ESP-IDF in here: can_bus.c joins it to the P4's
// controller, and test/ runs it on the host against pydronecan. Everything is called from one task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "campod.Capture_res.h"
#include "campod.PodStatus.h"

typedef struct {
    const char *name;
    volatile int32_t *value;
    int32_t min, max, start;
} pod_setting_t;

typedef struct {
    bool (*send)(uint32_t id, const uint8_t *data, uint8_t len);  // extended frame; false if full
    uint64_t (*now_us)(void);
    // Returns a campod.Capture error, with a reason.
    uint8_t (*capture)(bool start, const char *stream_id, char reason[91]);
    void (*time)(uint64_t utc_us, uint64_t at_us);  // it was utc_us when now_us() read at_us
    void (*status)(struct campod_PodStatus *s);
    void (*restart)(void);
    uint64_t (*last_pulse_us)(void);  // now_us() at the last PPS edge, or 0
    // A firmware update: begin returns NULL or why not; the image follows in order; end returns NULL and
    // the node restarts, or what was wrong with it. abandon after either has failed, or the source has.
    const char *(*update_begin)(void);
    bool (*update_write)(const uint8_t *data, uint16_t len);
    const char *(*update_end)(void);
    void (*update_abandon)(void);
    const pod_setting_t *settings;
    int nsettings;
    uint8_t unique_id[16];
    uint64_t image_id;  // the start of the image's SHA-256
} pod_node_config_t;

void pod_node_init(const pod_node_config_t *c);
void pod_node_receive(uint32_t id, const uint8_t *data, uint8_t len, uint64_t at_us);
void pod_node_poll(void);  // every few ms: what is due, and the transmit queue
uint8_t pod_node_id(void);  // 0 until the coordinator has given one
bool pod_node_updating(void);
