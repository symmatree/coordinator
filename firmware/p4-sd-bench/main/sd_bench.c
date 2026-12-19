// SD write throughput on the Olimex ESP32-P4-DevKit, for full-frame IMX708 raw stills.
//
// At UHS-I SDR50 (100 MHz, 1.8 V), writes RAW10-packed 4608x2592 frames from a PSRAM buffer
// four ways: through FAT in 1 MiB write() calls, and raw to the card's last GiB with one
// write command per cluster, per MiB and per frame. Each prints sustained MB/s and its
// slowest single write. The card must be FAT32 and is never formatted; the raw writes go to
// its last GiB, which is empty on a card that is not nearly full. README.md says why.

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
#include "ff.h"
// After ff.h: it uses FatFs's BYTE without including ff.h itself.
#include "diskio_sdmmc.h"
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
#define SECTOR 512u
#define FRAME_SECTORS (FRAME_BYTES / SECTOR)    // 29,160
#define MIB (1024u * 1024u)
#define FRAMES 10
#define RAW_REGION_BYTES (1024ull * MIB)        // the card's last GiB
#define RAW_ALIGN_SECTORS 8192u                 // start the region on a 4 MiB boundary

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

static double mb_per_s(uint64_t bytes, int64_t us)
{
    return us > 0 ? (double)bytes / (double)us : 0.0;  // bytes/us == MB/s (10^6)
}

typedef struct {
    int64_t total_us;
    int64_t worst_call_us;
    double slowest_frame;
    double fastest_frame;
    int frames;
} stats_t;

static void stats_frame(stats_t *s, int i, int64_t frame_us)
{
    double rate = mb_per_s(FRAME_BYTES, frame_us);
    printf("  frame %02d: %.1f ms, %.2f MB/s\n", i, frame_us / 1000.0, rate);
    s->total_us += frame_us;
    s->frames++;
    if (s->frames == 1 || rate < s->slowest_frame) {
        s->slowest_frame = rate;
    }
    if (rate > s->fastest_frame) {
        s->fastest_frame = rate;
    }
}

static void stats_record(const char *test, const stats_t *s, const char *failure)
{
    if (failure) {
        record("RESULT test=\"%s\" frames=%d failed=%s", test, s->frames, failure);
    }
    if (s->frames > 0) {
        record("RESULT test=\"%s\" frames=%d sustained_MBps=%.2f slowest_frame_MBps=%.2f "
               "fastest_frame_MBps=%.2f slowest_call_ms=%.1f",
               test, s->frames, mb_per_s((uint64_t)s->frames * FRAME_BYTES, s->total_us),
               s->slowest_frame, s->fastest_frame, s->worst_call_us / 1000.0);
    }
}

// Through FAT: one file per frame, 1 MiB write() calls, fsync and close counted.
static void test_fat(const uint8_t *frame)
{
    const char *test = "FAT, 1 MiB write() calls";
    printf("\n=== %s ===\n", test);
    stats_t s = {0};
    const char *failure = NULL;
    char path[32];
    for (int i = 0; i < FRAMES && !failure; i++) {
        snprintf(path, sizeof(path), MOUNT_POINT "/bench%02d.raw", i);
        int64_t t0 = esp_timer_get_time();
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) {
            failure = "open";
            break;
        }
        for (size_t off = 0; off < FRAME_BYTES;) {
            size_t len = FRAME_BYTES - off < MIB ? FRAME_BYTES - off : MIB;
            int64_t c0 = esp_timer_get_time();
            ssize_t n = write(fd, frame + off, len);
            int64_t c_us = esp_timer_get_time() - c0;
            if (n != (ssize_t)len) {
                failure = "write";
                break;
            }
            s.worst_call_us = c_us > s.worst_call_us ? c_us : s.worst_call_us;
            off += len;
        }
        fsync(fd);
        close(fd);
        if (!failure) {
            stats_frame(&s, i, esp_timer_get_time() - t0);
        }
    }
    stats_record(test, &s, failure);
    for (int i = 0; i < FRAMES; i++) {
        snprintf(path, sizeof(path), MOUNT_POINT "/bench%02d.raw", i);
        unlink(path);
    }
}

// Raw, bypassing FAT: consecutive frames into the card's last GiB, one write command per
// call_sectors (the last call of a frame takes the remainder).
static void test_raw(sdmmc_card_t *card, const uint8_t *frame, size_t base,
                     size_t call_sectors, const char *test)
{
    printf("\n=== %s ===\n", test);
    stats_t s = {0};
    const char *failure = NULL;
    static char err_name[48];
    for (int i = 0; i < FRAMES && !failure; i++) {
        size_t first = base + (size_t)i * FRAME_SECTORS;
        int64_t t0 = esp_timer_get_time();
        for (size_t done = 0; done < FRAME_SECTORS;) {
            size_t n = FRAME_SECTORS - done < call_sectors ? FRAME_SECTORS - done : call_sectors;
            int64_t c0 = esp_timer_get_time();
            esp_err_t err = sdmmc_write_sectors(card, frame + done * SECTOR, first + done, n);
            int64_t c_us = esp_timer_get_time() - c0;
            if (err != ESP_OK) {
                snprintf(err_name, sizeof(err_name), "%s", esp_err_to_name(err));
                failure = err_name;
                break;
            }
            s.worst_call_us = c_us > s.worst_call_us ? c_us : s.worst_call_us;
            done += n;
        }
        if (!failure) {
            stats_frame(&s, i, esp_timer_get_time() - t0);
        }
    }
    stats_record(test, &s, failure);
}

void app_main(void)
{
    // Power-cycle the card at every boot. A chip reset leaves it powered (R11 holds the
    // switch on), and a card left in 1.8 V UHS-I signalling by the last run fails
    // identification (send_scr: ESP_ERR_INVALID_CRC). Switching GPIO45 off with the bus
    // lines released did not clear it (2026-12-19, 1 s off): the lines' pull-ups, from LDO
    // VO4, can keep the card alive through its pins. So the lines are driven low while the
    // card is off, then released before it comes back.
    static const gpio_num_t sd_pins[] = {GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_39,
                                         GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};
    const size_t n_sd_pins = sizeof(sd_pins) / sizeof(sd_pins[0]);
    gpio_reset_pin(PIN_CARD_PWR);
    gpio_set_direction(PIN_CARD_PWR, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_CARD_PWR, 1);
    for (size_t i = 0; i < n_sd_pins; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
        gpio_set_direction(sd_pins[i], GPIO_MODE_OUTPUT);
        gpio_set_level(sd_pins[i], 0);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    for (size_t i = 0; i < n_sd_pins; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
    }
    gpio_set_level(PIN_CARD_PWR, 0);
    vTaskDelay(pdMS_TO_TICKS(100));

    // Cache-line aligned, so the SD host DMAs straight from PSRAM instead of copying through
    // an internal bounce buffer (sd_host_check_buffer_alignment). Every write starts at a
    // whole number of sectors into the frame, so every transfer stays aligned.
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

    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = SD_IO_LDO_CHAN};
    sd_pwr_ctrl_handle_t pwr = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr));

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_SDR50;
    // Clear only the flags this run does not use; the default's others include
    // SDMMC_HOST_FLAG_DEINIT_ARG, which unmount needs to release the slot.
    host.flags &= ~(SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    host.pwr_ctrl_handle = pwr;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    // The default P4 slot config names GPIO45-48 as data lines 4-7 for 8-bit mode; on
    // this board GPIO45 switches the card's power.
    slot.d4 = GPIO_NUM_NC;
    slot.d5 = GPIO_NUM_NC;
    slot.d6 = GPIO_NUM_NC;
    slot.d7 = GPIO_NUM_NC;
    slot.flags |= SDMMC_SLOT_FLAG_UHS1;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 0,
    };
    sdmmc_card_t *card = NULL;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(MOUNT_POINT, &host, &slot, &mount_config, &card);
    if (err != ESP_OK) {
        record("RESULT mount_failed=%s", esp_err_to_name(err));
    } else {
        sdmmc_card_print_info(stdout, card);

        char drv[3] = {(char)('0' + ff_diskio_get_pdrv_card(card)), ':', 0};
        DWORD free_clusters = 0;
        FATFS *fs = NULL;
        unsigned cluster_bytes = 0;
        if (f_getfree(drv, &free_clusters, &fs) == FR_OK) {
            cluster_bytes = fs->csize * SECTOR;
        }
        size_t capacity = (size_t)card->csd.capacity;
        size_t base = (capacity - RAW_REGION_BYTES / SECTOR) / RAW_ALIGN_SECTORS * RAW_ALIGN_SECTORS;
        // is_uhs1 is what the card supports; real_freq_khz is the clock in use.
        record("card: name=%s capacity_MB=%llu real_freq_khz=%d uhs1=%d fat_cluster_bytes=%u "
               "raw_region_start_sector=%u",
               card->cid.name, (unsigned long long)capacity * SECTOR / MIB,
               card->real_freq_khz, card->is_uhs1, cluster_bytes, (unsigned)base);

        test_fat(frame);
        if (cluster_bytes) {
            static char name[48];
            snprintf(name, sizeof(name), "raw, one command per cluster (%u B)", cluster_bytes);
            test_raw(card, frame, base, cluster_bytes / SECTOR, name);
        }
        test_raw(card, frame, base, MIB / SECTOR, "raw, one command per MiB");
        test_raw(card, frame, base, FRAME_SECTORS, "raw, one command per frame");

        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
    }
    sd_pwr_ctrl_del_on_chip_ldo(pwr);

    // Repeat the summary forever, so a terminal connected any time after the run sees it.
    for (unsigned n = 1;; n++) {
        printf("\n--- sd_bench summary (done; repeat %u, every 5 s) ---\n", n);
        for (int i = 0; i < s_nlines; i++) {
            printf("%s\n", s_lines[i]);
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
