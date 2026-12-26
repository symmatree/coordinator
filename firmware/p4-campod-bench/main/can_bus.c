#include "can_bus.h"

#include <string.h>

#include "base.h"

#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

// The CAN Pal: ../p4-link-bench/README.md.
#define CAN_TX_GPIO GPIO_NUM_22
#define CAN_RX_GPIO GPIO_NUM_23
// The coordinator's bridge (../p4-link-bench/feather-slcan) takes about 250 us to pass a frame on. At
// 1 Mbit/s they come every 130 us or so in a burst, and it loses every second one; at this, every 500.
#define BITRATE 250000
#define TX_DEPTH 32

typedef struct {
    uint32_t id;
    uint8_t len, data[8];
    int64_t at_us;
} frame_t;

static const char *TAG = "can_bus";
static twai_node_handle_t s_twai;
static QueueHandle_t s_rx;
static volatile uint32_t s_rx_lost, s_errors;
static pod_node_config_t s_config;

static bool IRAM_ATTR on_rx(twai_node_handle_t h, const twai_rx_done_event_data_t *e, void *u)
{
    frame_t f = {.at_us = esp_timer_get_time()};
    twai_frame_t t = {.buffer = f.data, .buffer_len = sizeof(f.data)};
    BaseType_t woken = pdFALSE;
    if (twai_node_receive_from_isr(h, &t) == ESP_OK && t.header.ide && !t.header.rtr) {
        f.id = t.header.id;
        f.len = t.header.dlc > 8 ? 8 : (uint8_t)t.header.dlc;
        if (xQueueSendFromISR(s_rx, &f, &woken) != pdTRUE) {
            s_rx_lost++;
        }
    }
    return woken == pdTRUE;
}

// The driver counts giving way to another frame among its bus errors; it is not one.
static bool IRAM_ATTR on_error(twai_node_handle_t h, const twai_error_event_data_t *e, void *u)
{
    twai_error_flags_t f = e->err_flags;
    f.arb_lost = 0;
    s_errors += f.val != 0;
    return false;
}

// The driver keeps a pointer to a frame until it has gone out, so each has a slot of its own, one more
// than can be waiting or on the wire.
static bool send(uint32_t id, const uint8_t *data, uint8_t len)
{
    static struct {
        twai_frame_t f;
        uint8_t data[8];
    } slot[TX_DEPTH + 2];
    static unsigned next;
    memcpy(slot[next].data, data, len);
    slot[next].f = (twai_frame_t){.header = {.id = id, .dlc = len, .ide = true},
                                  .buffer = slot[next].data, .buffer_len = len};
    if (twai_node_transmit(s_twai, &slot[next].f, 0) != ESP_OK) {
        return false;
    }
    next = (next + 1) % (TX_DEPTH + 2);
    return true;
}

static uint64_t now_us(void) { return (uint64_t)esp_timer_get_time(); }

uint16_t can_bus_errors(void)
{
    uint32_t n = s_errors + s_rx_lost;
    return n > UINT16_MAX ? UINT16_MAX : (uint16_t)n;
}

static void can_task(void *arg)
{
    pod_node_init(&s_config);
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    uint8_t id = 0;
    for (;;) {
        frame_t f;
        if (xQueueReceive(s_rx, &f, pdMS_TO_TICKS(10)) == pdTRUE) {
            do {
                pod_node_receive(f.id, f.data, f.len, (uint64_t)f.at_us);
            } while (xQueueReceive(s_rx, &f, 0) == pdTRUE);
        }
        pod_node_poll();
        esp_task_wdt_reset();
        base_poll(pod_node_id() != 0);
        if (pod_node_id() != id) {
            id = pod_node_id();
            ESP_LOGI(TAG, "node ID %u", id);
        }
        twai_node_status_t st;
        if (twai_node_get_info(s_twai, &st, NULL) == ESP_OK && st.state == TWAI_ERROR_BUS_OFF) {
            twai_node_recover(s_twai);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

static void (*s_time)(uint64_t, uint64_t);
static void on_time(uint64_t utc_us, uint64_t at_us)
{
    base_heard_time();
    s_time(utc_us, at_us);
}

void can_bus_start(pod_node_config_t *c)
{
    c->send = send;
    c->now_us = now_us;
    c->restart = esp_restart;
    s_time = c->time;
    c->time = on_time;
    c->update_write = base_update_write;
    c->update_end = base_update_end;
    c->update_abandon = base_update_abandon;
    ESP_ERROR_CHECK(esp_efuse_mac_get_default(c->unique_id));  // 6 bytes; the rest stay zero
    memcpy(&c->image_id, esp_app_get_description()->app_elf_sha256, sizeof(c->image_id));
    s_config = *c;
    s_rx = xQueueCreate(64, sizeof(frame_t));
    twai_onchip_node_config_t cfg = {
        .io_cfg = {.tx = CAN_TX_GPIO, .rx = CAN_RX_GPIO, .quanta_clk_out = -1, .bus_off_indicator = -1},
        .bit_timing = {.bitrate = BITRATE},
        .fail_retry_cnt = -1,
        .tx_queue_depth = TX_DEPTH,
    };
    ESP_ERROR_CHECK(twai_new_node_onchip(&cfg, &s_twai));
    twai_event_callbacks_t cbs = {.on_rx_done = on_rx, .on_error = on_error};
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(s_twai, &cbs, NULL));
    ESP_ERROR_CHECK(twai_node_enable(s_twai));
    xTaskCreatePinnedToCore(can_task, "can", 6144, NULL, 8, NULL, 0);
}
