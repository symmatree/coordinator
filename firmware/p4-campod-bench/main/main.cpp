// The camera pod on the Olimex ESP32-P4-DevKit. README.md says what each module is, and what each number means.
//
// From power-on it is on the CAN bus and the network, and the camera runs, held on the PPS. It records when it is told to.
//
// Memory: one RAW10 frame buffer (14.9 MB), one plane buffer (3 MB), and a ring of encoded planes in what PSRAM is
// left. One frame buffer is enough because at one frame a second the sensor sends a frame's lines in about 68 ms and is
// then silent for the rest of the second: the four planes have to be split out of the buffer before the next
// frame starts arriving into it.

#include <iterator>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_system.h"

#include "camera.hpp"
#include "can_bus.hpp"
#include "card.hpp"
#include "frame_lock.hpp"
#include "log.hpp"
#include "plane_encoder.hpp"
#include "recorder.hpp"
#include "ring.hpp"
#include "store.hpp"
#include "web_server.hpp"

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
    g_log.line("boot reset_reason=%s(%u) app=%s version=%s idf=%s elf_sha256=%s chip_rev=%u.%u",
               reason < std::size(kReasons) ? kReasons[reason] : "?", reason, app->project_name, app->version,
               app->idf_ver, sha, chip.revision / 100, chip.revision % 100);
}

extern "C" void app_main()
{
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 32 * 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    log_boot();

    static Camera camera;
    static FrameLock lock(camera);
    static PlaneEncoder encoder;
    static Ring ring;
    static Store store;
    static Recorder recorder({camera, lock, encoder, ring, store});

    // None of these waits on another: a pod with no card or no camera is still on the bus, and says so.
    can_bus_start(lock, recorder);
    web_server_start(recorder);
    // The frame and plane buffers before the ring, which takes what is left.
    const bool camera_ok = camera.find() && camera.set_up() && camera.allocate() && camera.start_receiver();
    if (camera_ok) {
        lock.start();
        camera.start(FrameLock::stamp_frame_end);
    }
    const bool card_ok = card_mount();
    if (camera_ok && card_ok && encoder.allocate() && ring.allocate() && encoder.start()) {
        store.start();
        recorder.run();
    }
    g_log.result("cannot record: camera=%d card=%d ring_mb=%.1f", camera_ok, card_ok, ring.capacity() / 1e6);
}
