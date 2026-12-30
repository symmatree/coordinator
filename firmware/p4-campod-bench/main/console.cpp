#include "console.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "mbedtls/base64.h"

#include "log.hpp"
#include "recording.hpp"
#include "stream_format.hpp"

void console_start()
{
    usb_serial_jtag_driver_config_t cfg = {.tx_buffer_size = 32 * 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&cfg));
    usb_serial_jtag_vfs_use_driver();
}

// Sends a plane of the run as base64, a line of 3 KB at a time, between P4FILE BEGIN and P4FILE END.
static void send_plane(const char *name)
{
    auto want = stream::parse_plane_name(name);
    int fd = want ? open(Recording::kPath, O_RDONLY) : -1;
    std::optional<stream::Located> at;
    if (fd >= 0) {
        at = stream::find_plane(fd, want->frame, want->plane);
    }
    if (!at || lseek(fd, at->offset, SEEK_SET) != at->offset) {
        printf("\nP4FILE NONE %s\n", name);
    } else {
        static uint8_t in[3072], out[4096 + 8];
        printf("\nP4FILE BEGIN %s %lu\n", name, (unsigned long)at->bytes);
        fflush(stdout);
        uint32_t crc = 0;
        for (uint32_t left = at->bytes; left > 0;) {
            ssize_t n = read(fd, in, std::min<size_t>(left, sizeof(in)));
            if (n <= 0) {
                break;
            }
            size_t len = 0;
            mbedtls_base64_encode(out, sizeof(out), &len, in, n);
            crc = esp_rom_crc32_le(crc, in, n);
            // Straight to the driver's ring: printf sends it a character at a time.
            out[len++] = '\n';
            usb_serial_jtag_write_bytes(out, len, portMAX_DELAY);
            left -= n;
        }
        printf("P4FILE END %08lx\n", (unsigned long)crc);
    }
    if (fd >= 0) {
        close(fd);
    }
}

void console_serve()
{
    static constexpr int64_t kEveryUs = 5000000;
    for (unsigned n = 1;; n++) {
        printf("\n--- campod_bench summary (done; repeat %u, every 5 s) ---\n", n);
        g_log.print_results();
        char cmd[40];
        size_t len = 0;
        for (int64_t until = esp_timer_get_time() + kEveryUs; esp_timer_get_time() < until;) {
            char ch;
            if (usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(100)) != 1) {
                continue;
            }
            if (ch != '\n' && len < sizeof(cmd) - 1) {
                cmd[len++] = ch;
                continue;
            }
            cmd[len] = 0;
            len = 0;
            if (strncmp(cmd, "get ", 4) == 0) {
                send_plane(cmd + 4);
                until = esp_timer_get_time() + kEveryUs;
            }
        }
    }
}
