#include "firmware.hpp"

#include <utility>

#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "log.hpp"

static constexpr int64_t kSecond = 1000000;
static constexpr int64_t kKeptAfter = 60 * kSecond, kTrialEnds = 300 * kSecond, kQuick = 30 * kSecond;
static constexpr uint32_t kQuickResets = 3;

// Kept through a reset, a brownout's included, and lost with the power.
static constexpr uint32_t kMagic = 0x9d0b2e51;
static RTC_NOINIT_ATTR struct {
    uint32_t magic, quick;
} s_kept;

void Firmware::start()
{
    if (s_kept.magic != kMagic || esp_reset_reason() == ESP_RST_POWERON) {
        s_kept.magic = kMagic;
        s_kept.quick = 0;
    }
    held_back_ = s_kept.quick >= kQuickResets;
    s_kept.quick = s_kept.quick + 1;
    esp_ota_img_states_t state;
    on_trial_ = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
                state == ESP_OTA_IMG_PENDING_VERIFY;
    if (on_trial_) {
        // A timer, not the CAN task: what is on trial may never start one.
        esp_timer_create_args_t args = {};
        args.callback = [](void *self) {
            if (((Firmware *)self)->on_trial_) {
                esp_restart();
            }
        };
        args.arg = this;
        args.name = "trial";
        esp_timer_handle_t timer;
        ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
        ESP_ERROR_CHECK(esp_timer_start_once(timer, kTrialEnds));
    }
    g_log.event("firmware slot=%s on_trial=%d quick_resets=%lu held_back=%d", esp_ota_get_running_partition()->label,
                on_trial_.load(), (unsigned long)(s_kept.quick - 1), held_back_);
}

void Firmware::poll(bool on_bus_with_coordinator)
{
    const int64_t now = esp_timer_get_time();
    if (!counted_ && now > kQuick) {
        counted_ = true;
        s_kept.quick = 0;
    }
    if (on_trial_ && now > kKeptAfter && on_bus_with_coordinator) {
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        on_trial_ = false;
        g_log.event("firmware kept");
    }
}

const char *Firmware::begin()
{
    if (on_trial_) {
        return "this firmware is still on trial";
    }
    slot_ = esp_ota_get_next_update_partition(nullptr);
    // Erased as it is written, a sector at a time, so the bus is not left waiting.
    if (!slot_ || esp_ota_begin(slot_, OTA_WITH_SEQUENTIAL_WRITES, &ota_) != ESP_OK) {
        return "no slot to write to";
    }
    return nullptr;
}

const char *Firmware::write(const uint8_t *data, size_t n)
{
    return esp_ota_write(ota_, data, n) == ESP_OK ? nullptr : "not firmware, or the flash could not be written";
}

const char *Firmware::end()
{
    esp_err_t err = esp_ota_end(std::exchange(ota_, 0));  // checks the image's SHA-256
    if (err == ESP_OK) {
        err = esp_ota_set_boot_partition(slot_);
    }
    g_log.event("firmware to=%s err=%s", slot_->label, esp_err_to_name(err));
    return err == ESP_OK ? nullptr : "not good firmware";
}

void Firmware::abandon()
{
    if (ota_) {
        esp_ota_abort(std::exchange(ota_, 0));
    }
}
