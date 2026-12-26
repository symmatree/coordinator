#include "base.h"

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"

#define SECOND 1000000ll
#define KEEP_AFTER (60 * SECOND)
#define TRIAL_ENDS (300 * SECOND)
#define QUICK (30 * SECOND)
#define QUICK_RESETS 3

static const char *TAG = "base";

// Kept through a reset, a brownout's included, and lost with the power.
#define MAGIC 0x9d0b2e51u
static RTC_NOINIT_ATTR struct {
    uint32_t magic, quick;
} s_kept;

static bool s_on_trial, s_counted;
static volatile int64_t s_time_at = -1;
static esp_timer_handle_t s_trial_timer;
static esp_ota_handle_t s_ota;
static const esp_partition_t *s_slot;

static void trial_over(void *arg)
{
    esp_restart();
}

bool base_start(void)
{
    if (s_kept.magic != MAGIC || esp_reset_reason() == ESP_RST_POWERON) {
        s_kept.magic = MAGIC;
        s_kept.quick = 0;
    }
    bool held = s_kept.quick >= QUICK_RESETS;
    s_kept.quick++;
    esp_ota_img_states_t state;
    s_on_trial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
                 state == ESP_OTA_IMG_PENDING_VERIFY;
    if (s_on_trial) {
        // A timer, not the CAN task: what is on trial may never start one.
        esp_timer_create_args_t a = {.callback = trial_over, .name = "trial"};
        ESP_ERROR_CHECK(esp_timer_create(&a, &s_trial_timer));
        ESP_ERROR_CHECK(esp_timer_start_once(s_trial_timer, TRIAL_ENDS));
    }
    ESP_LOGI(TAG, "slot %s on_trial=%d quick_resets=%lu held_back=%d", esp_ota_get_running_partition()->label,
             s_on_trial, (unsigned long)(s_kept.quick - 1), held);
    return held;
}

bool base_on_trial(void) { return s_on_trial; }
void base_heard_time(void) { s_time_at = esp_timer_get_time(); }

void base_poll(bool on_bus)
{
    int64_t now = esp_timer_get_time();
    if (!s_counted && now > QUICK) {
        s_counted = true;
        s_kept.quick = 0;
    }
    if (s_on_trial && now > KEEP_AFTER && on_bus && s_time_at > now - 5 * SECOND) {
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        s_on_trial = false;
        esp_timer_stop(s_trial_timer);
        ESP_LOGI(TAG, "this image is kept");
    }
}

const char *base_update_begin(void)
{
    if (s_on_trial) {
        return "this image is still on trial";
    }
    s_slot = esp_ota_get_next_update_partition(NULL);
    // Erased as it is written, a sector at a time, so the bus is not left waiting.
    if (!s_slot || esp_ota_begin(s_slot, OTA_WITH_SEQUENTIAL_WRITES, &s_ota) != ESP_OK) {
        return "no slot to write to";
    }
    return NULL;
}

bool base_update_write(const uint8_t *data, uint16_t len)
{
    return esp_ota_write(s_ota, data, len) == ESP_OK;
}

const char *base_update_end(void)
{
    esp_err_t err = esp_ota_end(s_ota);  // checks the image's SHA-256
    s_ota = 0;
    if (err == ESP_OK) {
        err = esp_ota_set_boot_partition(s_slot);
    }
    ESP_LOGI(TAG, "update to %s: %s", s_slot->label, esp_err_to_name(err));
    return err == ESP_OK ? NULL : "not a good image";
}

void base_update_abandon(void)
{
    if (s_ota) {
        esp_ota_abort(s_ota);
        s_ota = 0;
    }
}
