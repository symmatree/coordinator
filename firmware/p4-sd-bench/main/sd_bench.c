// SD write throughput on the Olimex ESP32-P4-DevKit, for full-frame IMX708 raw stills.
//
// Writes FRAMES_PER_MODE files of one RAW10-packed 4608x2592 frame each, from a PSRAM
// buffer, at each SD bus mode in turn, and prints sustained MB/s and the slowest single
// write. The card must be FAT32; it is never formatted. What the numbers are for: README.md.

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

static const char *TAG = "sd_bench";

// Olimex ESP32-P4-DevKit Rev F schematic: GPIO45 (SD1_PWR_EN) drives the gate of FET1, a
// P-channel switch from +3.3V to the card, with R11 pulling the gate to GND. Low = card on.
#define PIN_CARD_PWR GPIO_NUM_45
// The SD lines' pull-ups run from the on-chip LDO channel 4 (ESP_LDO_VO4), which is what
// lets the IO switch to 1.8 V for UHS-I.
#define SD_IO_LDO_CHAN 4

#define MOUNT_POINT "/sd"
#define FRAME_BYTES (4608u * 2592u * 10u / 8u)  // 14,929,920: one RAW10-packed full frame
#define CHUNK_BYTES (1024u * 1024u)             // one write() call
#define FRAMES_PER_MODE 10

typedef struct {
    const char *name;
    int freq_khz;
    bool uhs1;
    bool ddr;
} bench_mode_t;

// Run in this order: once the card has switched to 1.8 V it stays there until it is
// powered off, so every mode starts from a power cycle.
static const bench_mode_t MODES[] = {
    {"default speed, 20 MHz", SDMMC_FREQ_DEFAULT, false, false},
    {"high speed, 40 MHz", SDMMC_FREQ_HIGHSPEED, false, false},
    {"UHS-I SDR50, 100 MHz", SDMMC_FREQ_SDR50, true, false},
    {"UHS-I DDR50, 50 MHz", SDMMC_FREQ_DDR50, true, true},
};

static const gpio_num_t SD_PINS[] = {GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_39,
                                     GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};

static void card_power(bool on)
{
    if (!on) {
        // Release the bus first so the lines do not hold the card up through its pins.
        for (size_t i = 0; i < sizeof(SD_PINS) / sizeof(SD_PINS[0]); i++) {
            gpio_reset_pin(SD_PINS[i]);
            gpio_pullup_dis(SD_PINS[i]);
        }
    }
    gpio_set_level(PIN_CARD_PWR, on ? 0 : 1);
    vTaskDelay(pdMS_TO_TICKS(on ? 100 : 500));
}

// Every RESULT and card line, kept so the summary can be printed again after the run.
// A reset re-enumerates the USB Serial/JTAG port and the host's terminal drops, so
// anything printed before it reconnects is lost.
#define MAX_LINES 16
static char s_lines[MAX_LINES][320];
static int s_nlines;

static void record(const char *fmt, ...)
{
    if (s_nlines >= MAX_LINES) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_lines[s_nlines], sizeof(s_lines[0]), fmt, ap);
    va_end(ap);
    printf("%s\n", s_lines[s_nlines]);
    s_nlines++;
}

static double mb_per_s(size_t bytes, int64_t us)
{
    return us > 0 ? (double)bytes / (double)us : 0.0;  // bytes/us == MB/s (10^6)
}

static void run_mode(const bench_mode_t *m, const uint8_t *frame)
{
    printf("\n=== %s ===\n", m->name);

    card_power(false);
    card_power(true);

    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = SD_IO_LDO_CHAN};
    sd_pwr_ctrl_handle_t pwr = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr));

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = m->freq_khz;
    // Clear only what this mode does not use: the default's other flags include
    // SDMMC_HOST_FLAG_DEINIT_ARG, without which unmount calls the slot deinit with no
    // slot number and leaves the slot registered for the next mode.
    host.flags &= ~(SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    if (m->ddr) {
        host.flags |= SDMMC_HOST_FLAG_DDR;
    }
    host.pwr_ctrl_handle = pwr;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    // The default P4 slot config names GPIO45-48 as data lines 4-7 for 8-bit mode; on
    // this board GPIO45 switches the card's power.
    slot.d4 = GPIO_NUM_NC;
    slot.d5 = GPIO_NUM_NC;
    slot.d6 = GPIO_NUM_NC;
    slot.d7 = GPIO_NUM_NC;
    if (m->uhs1) {
        slot.flags |= SDMMC_SLOT_FLAG_UHS1;
    }

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 0,
    };
    sdmmc_card_t *card = NULL;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(MOUNT_POINT, &host, &slot, &mount_config, &card);
    if (err != ESP_OK) {
        record("RESULT mode=\"%s\" mount_failed=%s", m->name, esp_err_to_name(err));
        sd_pwr_ctrl_del_on_chip_ldo(pwr);
        return;
    }
    sdmmc_card_print_info(stdout, card);
    // is_uhs1 and is_ddr are what the card supports; real_freq_khz is the clock in use.
    record("card: mode=\"%s\" name=%s capacity_MB=%llu real_freq_khz=%d "
           "card_supports_uhs1=%d card_supports_ddr=%d",
           m->name, card->cid.name,
           (unsigned long long)card->csd.capacity * card->csd.sector_size / (1024 * 1024),
           card->real_freq_khz, card->is_uhs1, card->is_ddr);

    int64_t total_us = 0;
    int64_t worst_chunk_us = 0;
    double slowest_file = 1e9;
    double fastest_file = 0;
    int written = 0;
    char path[32];
    for (int i = 0; i < FRAMES_PER_MODE; i++) {
        snprintf(path, sizeof(path), MOUNT_POINT "/bench%02d.raw", i);
        int64_t t0 = esp_timer_get_time();
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) {
            record("RESULT mode=\"%s\" open_failed=%s", m->name, path);
            break;
        }
        size_t off = 0;
        bool ok = true;
        while (off < FRAME_BYTES) {
            size_t len = FRAME_BYTES - off < CHUNK_BYTES ? FRAME_BYTES - off : CHUNK_BYTES;
            int64_t c0 = esp_timer_get_time();
            ssize_t n = write(fd, frame + off, len);
            int64_t c_us = esp_timer_get_time() - c0;
            if (n != (ssize_t)len) {
                record("RESULT mode=\"%s\" write_failed file=%s offset=%u", m->name, path,
                       (unsigned)off);
                ok = false;
                break;
            }
            if (c_us > worst_chunk_us) {
                worst_chunk_us = c_us;
            }
            off += len;
        }
        fsync(fd);
        close(fd);
        int64_t file_us = esp_timer_get_time() - t0;
        if (!ok) {
            break;
        }
        double rate = mb_per_s(FRAME_BYTES, file_us);
        printf("file %02d: %.1f ms, %.2f MB/s\n", i, file_us / 1000.0, rate);
        total_us += file_us;
        written++;
        slowest_file = rate < slowest_file ? rate : slowest_file;
        fastest_file = rate > fastest_file ? rate : fastest_file;
    }

    if (written > 0) {
        record("RESULT mode=\"%s\" real_freq_khz=%d files=%d "
               "sustained_MBps=%.2f slowest_file_MBps=%.2f fastest_file_MBps=%.2f "
               "worst_1MiB_write_ms=%.1f",
               m->name, card->real_freq_khz, written,
               mb_per_s((size_t)written * FRAME_BYTES, total_us), slowest_file, fastest_file,
               worst_chunk_us / 1000.0);
    }

    for (int i = 0; i < written; i++) {
        snprintf(path, sizeof(path), MOUNT_POINT "/bench%02d.raw", i);
        unlink(path);
    }
    esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
    sd_pwr_ctrl_del_on_chip_ldo(pwr);
}

void app_main(void)
{
    gpio_reset_pin(PIN_CARD_PWR);
    gpio_set_direction(PIN_CARD_PWR, GPIO_MODE_OUTPUT);

    // Cache-line aligned, so the SD host DMAs straight from PSRAM instead of copying through
    // an internal bounce buffer (sd_host_check_buffer_alignment). FRAME_BYTES and the 1 MiB
    // writes are whole multiples of the cache line, so every transfer stays aligned.
    uint8_t *frame = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA |
                                                       MALLOC_CAP_CACHE_ALIGNED);
    if (!frame) {
        ESP_LOGE(TAG, "no PSRAM for a %u-byte frame", (unsigned)FRAME_BYTES);
        return;
    }
    for (size_t i = 0; i < FRAME_BYTES; i++) {
        frame[i] = (uint8_t)(i * 2654435761u >> 24);  // not compressible, not all one value
    }
    ESP_ERROR_CHECK(esp_cache_msync(frame, FRAME_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M));
    printf("frame: %u bytes in PSRAM at %p\n", (unsigned)FRAME_BYTES, frame);

    for (size_t i = 0; i < sizeof(MODES) / sizeof(MODES[0]); i++) {
        run_mode(&MODES[i], frame);
    }
    card_power(false);

    // Repeat the summary forever, so a terminal connected any time after the run sees it.
    for (unsigned n = 1;; n++) {
        printf("\n--- sd_bench summary (done; repeat %u, every 5 s) ---\n", n);
        for (int i = 0; i < s_nlines; i++) {
            printf("%s\n", s_lines[i]);
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
