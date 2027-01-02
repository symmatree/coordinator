#include "can_bus.hpp"

#include <cstring>

#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "can_node.hpp"
#include "frame_lock.hpp"
#include "log.hpp"
#include "recorder.hpp"

// The CAN Pal: ../../p4-link-bench/README.md.
static constexpr gpio_num_t kTx = GPIO_NUM_22, kRx = GPIO_NUM_23;
// The bridge on the coordinator loses frames that come back to back at 1 Mbit/s:
// ../../p4-link-bench/feather-slcan/README.md.
static constexpr uint32_t kBitrate = 250000;
static constexpr unsigned kTxDepth = 32;

struct Frame {
    uint32_t id;
    uint8_t len, data[8];
    int64_t at_us;
};

static QueueHandle_t s_received;
static twai_node_handle_t s_twai;

static bool IRAM_ATTR on_receive(twai_node_handle_t h, const twai_rx_done_event_data_t *, void *)
{
    Frame f = {};
    f.at_us = esp_timer_get_time();
    twai_frame_t t = {};
    t.buffer = f.data;
    t.buffer_len = sizeof(f.data);
    BaseType_t woken = pdFALSE;
    if (twai_node_receive_from_isr(h, &t) == ESP_OK && t.header.ide && !t.header.rtr) {
        f.id = t.header.id;
        f.len = t.header.dlc > 8 ? 8 : (uint8_t)t.header.dlc;
        xQueueSendFromISR(s_received, &f, &woken);
    }
    return woken == pdTRUE;
}

class Host final : public CanNode::Host {
   public:
    Host(FrameLock &lock, Recorder &recorder) : lock_(lock), recorder_(recorder) {}
    uint64_t now_us() override { return (uint64_t)esp_timer_get_time(); }
    uint16_t heartbeat() override { return lock_.heartbeat() | recorder_.heartbeat(); }
    void time(uint64_t utc_us, uint64_t at_us) override { lock_.set_time(utc_us, at_us); }
    void record_as(std::string_view stream_id) override { recorder_.record_as(stream_id); }
    bool send(uint32_t id, const uint8_t *data, uint8_t len) override;

   private:
    FrameLock &lock_;
    Recorder &recorder_;
};

// The driver keeps a pointer to a frame until it has gone out, so each has a slot of its own, one more
// than can be waiting or on the wire.
bool Host::send(uint32_t id, const uint8_t *data, uint8_t len)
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
    if (twai_node_transmit(s_twai, &s.f, 0) != ESP_OK) {
        return false;
    }
    next = (next + 1) % (kTxDepth + 2);
    return true;
}

static CanNode::Identity identity()
{
    CanNode::Identity who = {};
    ESP_ERROR_CHECK(esp_efuse_mac_get_default(who.board_id));  // 6 bytes; the rest stay zero
    memcpy(&who.image_id, esp_app_get_description()->app_elf_sha256, sizeof(who.image_id));
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    who.chip_major = chip.revision / 100;
    who.chip_minor = chip.revision % 100;
    return who;
}

static void can_task(void *host)
{
    static CanNode node(*(Host *)host, identity());
    for (uint8_t address = 0;;) {
        Frame f;
        for (TickType_t wait = pdMS_TO_TICKS(10); xQueueReceive(s_received, &f, wait) == pdTRUE; wait = 0) {
            node.receive(f.id, f.data, f.len, (uint64_t)f.at_us);
        }
        node.poll();
        if (node.address() != address) {
            address = node.address();
            g_log.result("can address=%u", address);
        }
        twai_node_status_t st;
        if (twai_node_get_info(s_twai, &st, nullptr) == ESP_OK && st.state == TWAI_ERROR_BUS_OFF) {
            twai_node_recover(s_twai);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

void can_bus_start(FrameLock &lock, Recorder &recorder)
{
    static Host host(lock, recorder);
    s_received = xQueueCreate(64, sizeof(Frame));
    twai_onchip_node_config_t cfg = {};
    cfg.io_cfg.tx = kTx;
    cfg.io_cfg.rx = kRx;
    cfg.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    cfg.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    cfg.bit_timing.bitrate = kBitrate;
    cfg.fail_retry_cnt = -1;
    cfg.tx_queue_depth = kTxDepth;
    ESP_ERROR_CHECK(twai_new_node_onchip(&cfg, &s_twai));
    twai_event_callbacks_t cbs = {};
    cbs.on_rx_done = on_receive;
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(s_twai, &cbs, nullptr));
    ESP_ERROR_CHECK(twai_node_enable(s_twai));
    xTaskCreatePinnedToCore(can_task, "can", 8192, &host, 8, nullptr, 0);
}
