#include "can_bus.hpp"

#include <cstring>

#include "driver/gpio.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_twai_onchip.h"
#include "freertos/task.h"

#include "log.hpp"

// The CAN Pal: ../../p4-link-bench/README.md.
static constexpr gpio_num_t kTx = GPIO_NUM_22, kRx = GPIO_NUM_23;
// The coordinator's bridge (../../p4-link-bench/feather-slcan) takes about 250 us to pass a frame on. At
// 1 Mbit/s they come every 130 us or so in a burst, and it loses every second one; at this, every 500.
static constexpr uint32_t kBitrate = 250000;
static constexpr unsigned kTxDepth = 32;

bool IRAM_ATTR CanBus::on_receive(twai_node_handle_t h, const twai_rx_done_event_data_t *e, void *self)
{
    CanBus *c = (CanBus *)self;
    Frame f = {};
    f.at_us = esp_timer_get_time();
    twai_frame_t t = {};
    t.buffer = f.data;
    t.buffer_len = sizeof(f.data);
    BaseType_t woken = pdFALSE;
    if (twai_node_receive_from_isr(h, &t) == ESP_OK && t.header.ide && !t.header.rtr) {
        f.id = t.header.id;
        f.len = t.header.dlc > 8 ? 8 : (uint8_t)t.header.dlc;
        if (xQueueSendFromISR(c->received_, &f, &woken) != pdTRUE) {
            c->lost_++;
        }
    }
    return woken == pdTRUE;
}

// The driver counts giving way to another frame among its bus errors; it is not one.
bool IRAM_ATTR CanBus::on_error(twai_node_handle_t h, const twai_error_event_data_t *e, void *self)
{
    twai_error_flags_t f = e->err_flags;
    f.arb_lost = 0;
    ((CanBus *)self)->errors_ += f.val != 0;
    return false;
}

// The driver keeps a pointer to a frame until it has gone out, so each has a slot of its own, one more
// than can be waiting or on the wire.
bool CanBus::send(uint32_t id, const uint8_t *data, uint8_t len)
{
    static struct {
        twai_frame_t f;
        uint8_t data[8];
    } slots[kTxDepth + 2];
    static unsigned next;
    auto &s = slots[next];
    memcpy(s.data, data, len);
    s.f = {};
    s.f.header.id = id;
    s.f.header.dlc = len;
    s.f.header.ide = true;
    s.f.buffer = s.data;
    s.f.buffer_len = len;
    if (twai_node_transmit(twai_, &s.f, 0) != ESP_OK) {
        return false;
    }
    next = (next + 1) % (kTxDepth + 2);
    return true;
}

uint64_t CanBus::now_us() { return (uint64_t)esp_timer_get_time(); }

void CanBus::start()
{
    received_ = xQueueCreate(64, sizeof(Frame));
    twai_onchip_node_config_t cfg = {};
    cfg.io_cfg.tx = kTx;
    cfg.io_cfg.rx = kRx;
    cfg.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    cfg.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    cfg.bit_timing.bitrate = kBitrate;
    cfg.fail_retry_cnt = -1;
    cfg.tx_queue_depth = kTxDepth;
    ESP_ERROR_CHECK(twai_new_node_onchip(&cfg, &twai_));
    twai_event_callbacks_t cbs = {};
    cbs.on_rx_done = on_receive;
    cbs.on_error = on_error;
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(twai_, &cbs, this));
    ESP_ERROR_CHECK(twai_node_enable(twai_));
    xTaskCreatePinnedToCore([](void *self) { ((CanBus *)self)->run_task(); }, "can", 8192, this, 8, nullptr, 0);
}

void CanBus::run_task()
{
    static pod::CanNode node(pod_, g_log.buffer(), *this);
    ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));
    for (uint8_t id = 0;;) {
        Frame f;
        for (TickType_t wait = pdMS_TO_TICKS(10); xQueueReceive(received_, &f, wait) == pdTRUE; wait = 0) {
            node.receive(f.id, f.data, f.len, (uint64_t)f.at_us);
        }
        node.poll();
        esp_task_wdt_reset();
        firmware_.poll(node.id() && node.hears_coordinator(now_us()));
        if (node.id() != id) {
            id = node.id();
            g_log.event("can node_id=%u", id);
        }
        twai_node_status_t st;
        if (twai_node_get_info(twai_, &st, nullptr) == ESP_OK && st.state == TWAI_ERROR_BUS_OFF) {
            twai_node_recover(twai_);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}
