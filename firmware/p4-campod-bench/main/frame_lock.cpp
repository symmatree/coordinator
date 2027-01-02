#include "frame_lock.hpp"

#include <algorithm>
#include <cmath>

#include "driver/gpio.h"
#include "driver/mcpwm_cap.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/mcpwm_ll.h"

#include "geometry.hpp"
#include "heartbeat.hpp"
#include "log.hpp"
#include "pps_lock.h"

static constexpr gpio_num_t kPpsPin = GPIO_NUM_21;
enum Channel : int { kPulse, kFrameEnd, kChannels };  // capture channels, in the order they are made

struct Stamp {
    int channel;
    uint32_t count;
    int64_t at_us;
};

static QueueHandle_t s_stamps;

static bool IRAM_ATTR on_stamp(mcpwm_cap_channel_handle_t h, const mcpwm_capture_event_data_t *e, void *channel)
{
    Stamp s = {.channel = (int)(intptr_t)channel, .count = e->cap_value, .at_us = esp_timer_get_time()};
    BaseType_t woken = pdFALSE;
    xQueueSendFromISR(s_stamps, &s, &woken);
    return woken == pdTRUE;
}

void FrameLock::stamp_frame_end() { mcpwm_ll_trigger_soft_capture(MCPWM_LL_GET_HW(0), kFrameEnd); }

void FrameLock::start()
{
    s_stamps = xQueueCreate(32, sizeof(Stamp));
    labels_ = xQueueCreate(64, sizeof(Label));
    mcpwm_cap_timer_handle_t timer = nullptr;
    mcpwm_capture_timer_config_t tcfg = {};
    tcfg.group_id = 0;
    tcfg.clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT;
    ESP_ERROR_CHECK(mcpwm_new_capture_timer(&tcfg, &timer));
    for (int i = 0; i < kChannels; i++) {
        mcpwm_capture_channel_config_t ccfg = {};
        ccfg.gpio_num = i == kPulse ? kPpsPin : GPIO_NUM_NC;
        ccfg.prescale = 1;
        ccfg.flags.neg_edge = i == kPulse;
        mcpwm_cap_channel_handle_t ch = nullptr;
        ESP_ERROR_CHECK(mcpwm_new_capture_channel(timer, &ccfg, &ch));
        mcpwm_capture_event_callbacks_t cbs = {.on_cap = on_stamp};
        ESP_ERROR_CHECK(mcpwm_capture_channel_register_event_callbacks(ch, &cbs, (void *)(intptr_t)i));
        ESP_ERROR_CHECK(mcpwm_capture_channel_enable(ch));
    }
    ESP_ERROR_CHECK(gpio_pulldown_en(kPpsPin));
    ESP_ERROR_CHECK(mcpwm_capture_timer_enable(timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_start(timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_get_resolution(timer, &hz_));
    xTaskCreatePinnedToCore([](void *self) { ((FrameLock *)self)->run(); }, "pps_lock", 6144, this, 10, nullptr, 1);
}

void FrameLock::run()
{
    // The shortest frame leaves the split its time: 0.72 s, less the readout, is 652 ms. The
    // longest is the 16-bit register's, less what libcamera leaves (0xffdc).
    const pps_lock_config_t cfg = {.hz = (double)hz_, .line_s = kLineSeconds, .base_lines = (int)kFrameLines1s,
                                   .min_lines = 27400, .max_lines = 65500,
                                   .mid_lines = (kHeight + Camera::kExposureLines) / 2.0};
    pps_lock_t lock;
    pps_lock_init(&lock, &cfg);
    int written[PPS_LOCK_DELAY];  // frame lengths, by frame number
    std::fill(std::begin(written), std::end(written), (int)kFrameLines1s);
    for (;;) {
        Stamp s;
        xQueueReceive(s_stamps, &s, portMAX_DELAY);
        if (s.channel == kPulse) {
            const double dt = pps_lock_pulse(&lock, s.count);
            {
                std::lock_guard guard(mutex_);
                pulse_us_ = s.at_us;
                pulse_ = lock.pulse;
            }
            if (dt != 0 && (dt < 0.999 || dt > 1.001)) {
                g_log.line("pps interval_s=%.6f", dt);
            }
            continue;
        }
        pps_lock_out_t o;
        pps_lock_frame(&lock, s.count, &o);
        const esp_err_t err = camera_.set_frame_lines(o.lines);
        frames_++;
        if (err != ESP_OK) {
            g_log.line("lock sensor_frame=%lu i2c=%s", (unsigned long)frames_, esp_err_to_name(err));
        }
        written[frames_ % PPS_LOCK_DELAY] = o.lines;
        // The period that has just begun was set PPS_LOCK_DELAY - 1 frames ago. Less 1 ms in hand.
        const int period = written[(frames_ + 1) % PPS_LOCK_DELAY];
        Label label = {.sensor_frame = frames_, .pulse = o.valid ? o.pulse : Label::kNoPulse, .second = 0,
                       .exposure_lines = Camera::kExposureLines, .offset_us = o.valid ? (float)(o.err_s * 1e6) : 0,
                       .end_us = s.at_us,
                       .window_us = (int64_t)((period - (int)kHeight) * kLineSeconds * 1e6) - 1000, .lines = o.lines};
        {
            std::lock_guard guard(mutex_);
            frame_us_ = s.at_us;
            aligned_ = o.valid && std::fabs(label.offset_us) < kToleranceUs;
            if (o.valid && second_of_0_) {
                label.second = *second_of_0_ + o.pulse;
            }
        }
        xQueueSend(labels_, &label, 0);
    }
}

std::optional<Label> FrameLock::next(uint32_t timeout_ms)
{
    Label l;
    return xQueueReceive(labels_, &l, pdMS_TO_TICKS(timeout_ms)) == pdTRUE ? std::optional(l) : std::nullopt;
}

uint16_t FrameLock::heartbeat() const
{
    // Frames and pulses come a second apart: half as long again without one is one missed.
    static constexpr int64_t kLate = 1500000;
    std::lock_guard guard(mutex_);
    const int64_t now = esp_timer_get_time();
    const bool pps = pulse_us_ && now - pulse_us_ < kLate, camera = frame_us_ && now - frame_us_ < kLate;
    return (camera ? Heartbeat::kCamera : 0) | (pps ? Heartbeat::kPps : 0) |
           (second_of_0_ ? Heartbeat::kTimeKnown : 0) | (camera && pps && aligned_ ? Heartbeat::kAligned : 0);
}

void FrameLock::set_time(uint64_t utc_us, uint64_t at_us)
{
    uint32_t pulse, second_of_0;
    {
        std::lock_guard guard(mutex_);
        const int64_t since = (int64_t)at_us - pulse_us_;
        if (pulse_us_ == 0 || since < 0 || since > 1000000) {
            return;  // no pulse to name
        }
        pulse = pulse_;
        second_of_0 = (uint32_t)((utc_us - since + 500000) / 1000000) - pulse;
        if (second_of_0_ == second_of_0) {
            return;
        }
        second_of_0_ = second_of_0;
    }
    g_log.result("time pulse=%lu is second=%lu", (unsigned long)pulse, (unsigned long)(second_of_0 + pulse));
}
