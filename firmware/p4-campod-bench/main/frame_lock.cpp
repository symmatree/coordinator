#include "frame_lock.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "driver/gpio.h"
#include "driver/mcpwm_cap.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/mcpwm_ll.h"

#include "geometry.hpp"
#include "log.hpp"
#include "pps_lock.h"

static constexpr gpio_num_t kPpsPin = GPIO_NUM_21;
enum Channel : int { kPulse, kFrameEnd, kChannels };  // capture channels, in the order they are made

struct Stamp {
    int channel;
    uint32_t count;
};

static QueueHandle_t s_stamps;
static volatile unsigned s_stamps_lost;

static bool IRAM_ATTR on_stamp(mcpwm_cap_channel_handle_t h, const mcpwm_capture_event_data_t *e, void *channel)
{
    Stamp s = {.channel = (int)(intptr_t)channel, .count = e->cap_value};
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
    for (;;) {
        Stamp s;
        xQueueReceive(s_stamps, &s, portMAX_DELAY);
        if (s.channel == kPulse) {
            double dt = pps_lock_pulse(&lock, s.count);
            if (dt != 0 && (dt < 0.999 || dt > 1.001)) {
                odd_pulses_++;
                g_log.line("pps interval_s=%.6f", dt);
            }
            continue;
        }
        pps_lock_out_t o;
        pps_lock_frame(&lock, s.count, &o);
        esp_err_t err = camera_.set_frame_lines(o.lines);
        write_errors_ += err != ESP_OK;
        frames_++;
        if (!o.valid) {
            g_log.line("lock sensor_frame=%d no pulse yet", frames_);
            continue;
        }
        double us = o.err_s * 1e6;
        count(us, o.jump);
        printf("lock %d pulse %lu err_us %+.1f lines %d%s\n", frames_, (unsigned long)o.pulse, us, o.lines,
               o.jump ? " jump" : "");
        g_log.line("lock sensor_frame=%d pulse=%lu err_us=%.2f lines=%d integral=%.3f jump=%d i2c=%s", frames_,
                   (unsigned long)o.pulse, us, o.lines, lock.integral, o.jump, esp_err_to_name(err));
    }
}

void FrameLock::count(double err_us, bool jump)
{
    double size = std::fabs(err_us);
    jumps_ += jump;
    if (!locked_at_ && size < kToleranceUs) {
        locked_at_ = frames_;
    }
    if (locked_at_ && frames_ >= locked_at_ + kSettleFrames) {
        counted_++;
        outside_ += size > kToleranceUs;
        sum_ += err_us;
        sum2_ += err_us * err_us;
        worst_ = std::max(worst_, size);
    }
}

void FrameLock::log_result() const
{
    double n = counted_ ? counted_ : 1;
    g_log.result("RESULT test=\"pps lock\" sensor_frames=%d inside_%.0fus_from_frame=%d jumps=%d "
                 "then_frames=%d outside=%d err_us_mean=%.2f err_us_rms=%.2f err_us_worst=%.2f "
                 "odd_pulses=%d stamps_lost=%u write_errors=%d",
                 frames_, kToleranceUs, locked_at_, jumps_, counted_, outside_, sum_ / n, std::sqrt(sum2_ / n),
                 worst_, odd_pulses_, s_stamps_lost, write_errors_);
}
