#include "frame_lock.hpp"

#include <algorithm>

#include "driver/gpio.h"
#include "driver/mcpwm_cap.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "hal/mcpwm_ll.h"

#include "geometry.hpp"
#include "log.hpp"

static constexpr gpio_num_t kPpsPin = GPIO_NUM_21;
enum Channel : int { kPulse, kFrameEnd, kChannels };  // capture channels, in the order they are made

struct Stamp {
    int channel;
    uint32_t count;
    int64_t at_us;
};

static QueueHandle_t s_stamps;
static volatile uint32_t s_stamps_lost;

static bool IRAM_ATTR on_stamp(mcpwm_cap_channel_handle_t h, const mcpwm_capture_event_data_t *e, void *channel)
{
    Stamp s = {.channel = (int)(intptr_t)channel, .count = e->cap_value, .at_us = esp_timer_get_time()};
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(s_stamps, &s, &woken) != pdTRUE) {
        s_stamps_lost = s_stamps_lost + 1;
    }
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
    uint32_t hz = 0;
    ESP_ERROR_CHECK(mcpwm_capture_timer_get_resolution(timer, &hz));

    exposure_ = Camera::kExposureLines;
    // The shortest frame leaves the split its time: 0.72 s, less the readout, is 652 ms. The
    // longest is the 16-bit register's, less what libcamera leaves (0xffdc).
    const pps_lock_config_t cfg = {.hz = (double)hz, .line_s = kLineSeconds, .base_lines = (int)kFrameLines1s,
                                   .min_lines = 27400, .max_lines = 65500, .offset_s = 0,
                                   .mid_lines = (kHeight + exposure_) / 2.0};
    pps_lock_init(&lock_, &cfg);
    std::fill(std::begin(written_), std::end(written_), (int)kFrameLines1s);
    xTaskCreatePinnedToCore([](void *self) { ((FrameLock *)self)->run(); }, "pps_lock", 6144, this, 10, nullptr, 1);
}

void FrameLock::run()
{
    for (uint32_t lost = 0;;) {
        Stamp s;
        xQueueReceive(s_stamps, &s, portMAX_DELAY);
        if (s.channel == kPulse) {
            on_pulse(s.count, s.at_us);
        } else {
            on_frame(s.count, s.at_us);
        }
        if (const uint32_t n = s_stamps_lost; n != lost) {
            g_log.event("stamps lost=%lu", (unsigned long)n);
            lost = n;
        }
    }
}

void FrameLock::on_pulse(uint32_t count, int64_t at_us)
{
    const double dt = pps_lock_pulse(&lock_, count);
    {
        std::lock_guard lock(mutex_);
        pulse_us_ = at_us;
        pulse_ = lock_.pulse;
    }
    if (dt != 0 && (dt < 0.999 || dt > 1.001)) {
        odd_pulses_++;
        g_log.event("pps interval_s=%.6f", dt);
    }
}

void FrameLock::apply_settings()
{
    if (const int32_t e = settings_.exposure_lines; e != exposure_) {
        exposure_ = e;
        lock_.c.mid_lines = (kHeight + e) / 2.0;
        camera_.set_exposure(e);
    }
    if (const bool mark = settings_.test_mark_frames; mark || marking_) {
        marking_ = mark;
        camera_.paint(mark ? 200 + 40 * (frames_ % 16) : 0);
    }
}

void FrameLock::on_frame(uint32_t count, int64_t at_us)
{
    frames_++;
    pps_lock_out_t o;
    lock_.c.offset_s = settings_.lock_offset_us / 1e6;
    pps_lock_frame(&lock_, count, &o);
    const bool written = camera_.set_frame_lines(o.lines);
    lines_ = o.lines;
    apply_settings();

    written_[frames_ % PPS_LOCK_DELAY] = o.lines;
    // The period that has just begun was set PPS_LOCK_DELAY - 1 frames ago. Less 1 ms in hand.
    const int period = written_[(frames_ + 1) % PPS_LOCK_DELAY];
    Label label = {.sensor_frame = frames_, .pulse = o.valid ? o.pulse : Label::kNoPulse, .second = 0,
                   .exposure_lines = (uint32_t)exposure_,
                   .offset_us = o.valid ? (float)((o.err_s + lock_.c.offset_s) * 1e6) : 0, .end_us = at_us,
                   .window_us = (int64_t)((period - (int)kHeight) * kLineSeconds * 1e6) - 1000};
    {
        std::lock_guard lock(mutex_);
        if (o.valid && second_of_0_) {
            label.second = *second_of_0_ + o.pulse;
        }
        last_ = label;
    }
    xQueueSend(labels_, &label, 0);  // full when nothing is recording; then it is emptied first
    g_log.line("lock sensor_frame=%lu pulse=%lu second=%lu err_us=%.2f lines=%d integral=%.3f jump=%d written=%d",
               (unsigned long)frames_, (unsigned long)label.pulse, (unsigned long)label.second, o.err_s * 1e6, o.lines,
               lock_.integral, o.jump, written);
}

std::optional<Label> FrameLock::next(uint32_t timeout_ms)
{
    Label l;
    return xQueueReceive(labels_, &l, pdMS_TO_TICKS(timeout_ms)) == pdTRUE ? std::optional(l) : std::nullopt;
}

void FrameLock::set_time(uint64_t utc_us, uint64_t at_us)
{
    bool changed;
    uint32_t pulse, second_of_0;
    int64_t at_pulse;
    {
        std::lock_guard lock(mutex_);
        const int64_t since = (int64_t)at_us - pulse_us_;
        if (pulse_us_ == 0 || since < 0 || since > 1500000) {
            return;  // no pulse to name
        }
        pulse = pulse_;
        at_pulse = (int64_t)utc_us - since;
        second_of_0 = (uint32_t)((at_pulse + 500000) / 1000000) - pulse;
        changed = second_of_0_ != second_of_0;
        second_of_0_ = second_of_0;
    }
    if (changed) {
        // The remainder is the message's time on the way, and any error of the sender's clock.
        g_log.event("time pulse=%lu is second=%lu remainder_ms=%.1f", (unsigned long)pulse,
                    (unsigned long)(second_of_0 + pulse),
                    (at_pulse - (int64_t)(second_of_0 + pulse) * 1000000) / 1000.0);
    }
}

Label FrameLock::last() const
{
    std::lock_guard lock(mutex_);
    return last_;
}

bool FrameLock::time_known() const
{
    std::lock_guard lock(mutex_);
    return second_of_0_.has_value();
}

int64_t FrameLock::last_pulse_us() const
{
    std::lock_guard lock(mutex_);
    return pulse_us_;
}
