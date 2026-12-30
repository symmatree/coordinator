// The campod capture path on the Olimex ESP32-P4-DevKit, end to end: the IMX708 at full resolution, one
// frame a second, each frame split into its four Bayer planes at 8 bits, encoded as grayscale JPEGs by the
// hardware encoder, and written to the SD card as one preallocated stream. README.md says why, what each
// module is, and what each number means.
//
// Memory: one RAW10 frame buffer (14.9 MB), one plane buffer (3 MB), and a ring of encoded planes in what
// PSRAM is left. One frame buffer is enough because at one frame a second the sensor sends a frame's lines
// in about 68 ms and is then silent for the rest of the second: the four planes have to be split out of
// the buffer before the next frame starts arriving into it. A frame whose split finishes later is counted
// as overrun.

#include <sys/stat.h>

#include <cstdio>
#include <iterator>
#include <memory>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "esp_system.h"

#include "camera.hpp"
#include "card.hpp"
#include "console.hpp"
#include "frame_lock.hpp"
#include "log.hpp"
#include "plane_encoder.hpp"
#include "recording.hpp"
#include "ring.hpp"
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

// With no recording, the lines so far are the only record of why. One small file, once.
static void save_boot_log()
{
    std::string_view text = g_log.take();
    mkdir(RECORDINGS, 0775);
    if (FILE *f = fopen(RECORDINGS "/boot.log", "w")) {
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
    }
}

extern "C" void app_main()
{
    console_start();
    ESP_LOGI("main", "start");
    log_boot();

    static Camera camera;
    static PlaneEncoder encoder;
    static Ring ring;
    static FrameLock lock(camera);

    // The card first. The frame and plane buffers before the ring, which takes what is left.
    const bool card = card_mount();
    bool ok = card && camera.find() && camera.set_up();
    ok = ok && camera.allocate() && encoder.allocate() && ring.allocate() && encoder.start();
    g_log.result("RESULT test=\"setup\" card=%d ok=%d ring_MB=%.1f", card, ok, ring.capacity() / 1e6);

    auto recording = std::make_unique<Recording>(camera, encoder, ring);
    if (ok && camera.start_receiver() && recording->open()) {
        recording->begin();
        lock.start();
        camera.start(FrameLock::stamp_frame_end);
        recording->run();
        camera.stop();
        recording->end();
        recording->read_back();
        recording->log_result();
        lock.log_result();
    } else if (card) {
        save_boot_log();
    }

    // The card stays mounted for the server.
    if (card) {
        web_server_start();
    }
    console_serve();
}
