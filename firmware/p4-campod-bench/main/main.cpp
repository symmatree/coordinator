// The camera pod on the Olimex ESP32-P4-DevKit: docs/pod-model.md, over CAN and Ethernet. README.md says what
// each module is, and what each number means.
//
// Memory: one RAW10 frame buffer (14.9 MB), one plane buffer (3 MB), 1 MB of log, and a ring of encoded
// planes in what PSRAM is left. One frame buffer is enough because at one frame a second the sensor sends a
// frame's lines in about 68 ms and is then silent for the rest of the second: the four planes have to be
// split out of the buffer before the next frame starts arriving into it.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "driver/temperature_sensor.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "camera.hpp"
#include "can_bus.hpp"
#include "card.hpp"
#include "firmware.hpp"
#include "frame_lock.hpp"
#include "log.hpp"
#include "plane_encoder.hpp"
#include "pod.hpp"
#include "recorder.hpp"
#include "ring.hpp"
#include "settings.hpp"
#include "store.hpp"
#include "web_server.hpp"

static pod::Identity identity()
{
    pod::Identity who = {};
    who.kind = "campod.p4";
    ESP_ERROR_CHECK(esp_efuse_mac_get_default(who.board_id));  // 6 bytes; the rest stay zero
    memcpy(&who.image_id, esp_app_get_description()->app_elf_sha256, sizeof(who.image_id));
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    who.chip_major = chip.revision / 100;
    who.chip_minor = chip.revision % 100;
    return who;
}

// The P4 pod: its parts, and what the model asks of them.
class P4Pod final : public pod::Device {
   public:
    void start();
    [[noreturn]] void run();

    void log(std::string_view line) override { g_log.add(line, !line.starts_with("status ")); }
    pod::Status status() override;
    void time(uint64_t utc_us, uint64_t at_us) override { lock_.set_time(utc_us, at_us); }
    void restart() override;
    std::vector<pod::File> list() override { return card_mhz_ ? store_.list() : std::vector<pod::File>(); }
    bool remove(const std::string &name) override { return card_mhz_ && store_.remove(name); }
    const char *update_begin() override { return firmware_.begin(); }
    const char *update_write(const uint8_t *data, size_t n) override { return firmware_.write(data, n); }
    const char *update_end() override { return firmware_.end(); }
    void update_abandon() override { firmware_.abandon(); }

   private:
    const char *start_capture();  // null, or why it can't

    Settings settings_;
    pod::Pod pod_{*this, identity(),
                  {&settings_.exposure_lines, &settings_.gain_code, &settings_.lock_offset_us, &settings_.jpeg_quality,
                   &settings_.test_plane_bytes, &settings_.test_mark_frames}};
    Firmware firmware_;
    Store store_;
    Camera camera_;
    FrameLock lock_{camera_, settings_};
    PlaneEncoder encoder_;
    Ring ring_;
    Recorder recorder_{{pod_, settings_, camera_, lock_, encoder_, ring_, store_}};
    CanBus can_{pod_, firmware_, [this] { return (uint64_t)lock_.last_pulse_us(); },
                [this](std::function<void()> job) {
                    // With no card there is no card's task, and nothing that takes time.
                    card_mhz_ ? store_.run(std::move(job)) : job();
                }};
    std::atomic<int> card_mhz_ = 0;
    temperature_sensor_handle_t chip_temperature_ = nullptr;
};

static void log_boot()
{
    const esp_app_desc_t *app = esp_app_get_description();
    char sha[17];
    esp_app_get_elf_sha256(sha, sizeof(sha));
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    // In esp_reset_reason_t's order (IDF v6.1.1).
    static const char *const kReasons[] = {"unknown", "power-on", "external", "software", "panic",
                                           "interrupt-watchdog", "task-watchdog", "watchdog",
                                           "deep-sleep", "brownout", "sdio", "usb", "jtag",
                                           "efuse", "power-glitch", "cpu-lockup"};
    const unsigned reason = esp_reset_reason();
    g_log.event("boot reset_reason=%s(%u) app=%s version=%s idf=%s elf_sha256=%s chip_rev=%u.%u",
                reason < std::size(kReasons) ? kReasons[reason] : "?", reason, app->project_name, app->version,
                app->idf_ver, sha, chip.revision / 100, chip.revision % 100);
}

void P4Pod::start()
{
    temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&cfg, &chip_temperature_) != ESP_OK ||
        temperature_sensor_enable(chip_temperature_) != ESP_OK) {
        chip_temperature_ = nullptr;
    }
    // The bus before anything that can fail.
    firmware_.start();
    can_.start();
    // In a task of its own: the status is taken whatever the rest is doing.
    xTaskCreatePinnedToCore(
        [](void *self) {
            for (TickType_t at = xTaskGetTickCount();;) {
                ((P4Pod *)self)->pod_.take_status();
                vTaskDelayUntil(&at, pdMS_TO_TICKS(1000));
            }
        },
        "status", 6144, this, 7, nullptr, 0);
}

const char *P4Pod::start_capture()
{
    if (firmware_.held_back()) {
        return "held back after quick resets; restart to try again";
    }
    const int mhz = card_mount();
    if (!mhz) {
        return "the card did not mount";
    }
    store_.start();
    card_mhz_ = mhz;  // from here the channels can ask for what is on it
    // The frame and plane buffers before the ring, which takes what is left.
    if (!camera_.find() || !camera_.set_up()) {
        return "the camera did not answer";
    }
    if (!camera_.allocate() || !encoder_.allocate() || !ring_.allocate() || !encoder_.start()) {
        return "not enough memory";
    }
    if (!camera_.start_receiver()) {
        return "the camera did not start";
    }
    // From here the camera runs, and is held on the pulse, whether or not anything is recorded.
    lock_.start();
    camera_.start(FrameLock::stamp_frame_end);
    return nullptr;
}

void P4Pod::run()
{
    const char *unable = start_capture();
    g_log.event("ready unable=\"%s\" ring_mb=%.1f at_ms=%.0f", unable ? unable : "", ring_.capacity() / 1e6,
                esp_timer_get_time() / 1000.0);
    if (!firmware_.held_back()) {
        web_server_start(pod_);
    }
    if (!unable) {
        recorder_.run();
    }
    for (;; vTaskDelay(pdMS_TO_TICKS(100))) {
        pod_.not_recording(pod_.to_record().empty() ? "" : unable);
    }
}

pod::Status P4Pod::status()
{
    pod::Status s;
    recorder_.counts().fill(&s);
    const Label last = lock_.last();
    s.sensor_frame = last.sensor_frame;
    s.second = last.second;
    s.offset_us = last.offset_us;
    s.exposure_lines = last.exposure_lines;
    s.frame_lines = lock_.frame_lines();
    s.odd_pulses = lock_.odd_pulses();
    s.time_known = lock_.time_known();
    s.card_mhz = card_mhz_;
    s.card_mounted = s.card_mhz != 0;
    s.card_free_mb = store_.free_mb();
    s.reserving = store_.reserving();
    s.buffer_peak_percent = ring_.take_peak_percent();
    s.camera_streaming = camera_.streaming();
    s.sensor_celsius = s.camera_streaming ? camera_.celsius() : 0;
    s.i2c_errors = camera_.i2c_errors();
    s.link_errors = camera_.link_errors();
    float c = 0;
    if (chip_temperature_ && temperature_sensor_get_celsius(chip_temperature_, &c) == ESP_OK) {
        s.chip_celsius = (int32_t)std::lrint(c);
    }
    s.reset_reason = esp_reset_reason();
    s.uptime_s = esp_timer_get_time() / 1000000;
    s.bus_errors = can_.errors();
    s.on_trial = firmware_.on_trial();
    s.held_back = firmware_.held_back();
    return s;
}

// In a moment, so that the answer gets out.
void P4Pod::restart()
{
    esp_timer_create_args_t args = {};
    args.callback = [](void *) { esp_restart(); };
    args.name = "restart";
    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_once(timer, 300000));
}

extern "C" void app_main()
{
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 32 * 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    g_log.begin();
    log_boot();
    static P4Pod pod;
    pod.start();
    pod.run();
}
