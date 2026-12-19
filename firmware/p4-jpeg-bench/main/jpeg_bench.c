// Per-plane JPEG on the Olimex ESP32-P4-DevKit: can full-resolution IMX708 frames be stored
// as four grayscale JPEGs, one per Bayer plane, fast enough and small enough?
//
// Takes an 8-bit RGGB 4608x2592 mosaic (from the mosaic partition, written by make_mosaic.py,
// or synthetic if that is empty), splits it into its four 2304x1296 planes on the CPU, and
// encodes each with the hardware JPEG encoder as GRAY. First a quality sweep on one frame
// (sizes and times), then ten frames at RUN_QUALITY written to the SD card at UHS-I SDR50
// through FAT, timed end to end. README.md says why.

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>

#include "driver/gpio.h"
#include "driver/jpeg_encode.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "soc/sdmmc_struct.h"

static const char *TAG = "jpeg_bench";

// Olimex ESP32-P4-DevKit Rev F: GPIO45 switches the card's power (P-FET, low = on); it and
// the SD lines are in VDDPST_5, fed with the SD pull-ups from LDO VO4. firmware/p4-sd-bench's
// README.md has the power-cycle story.
#define PIN_CARD_PWR GPIO_NUM_45
#define SD_IO_LDO_CHAN 4
#define MOUNT_POINT "/sd"

#define WIDTH 4608u
#define HEIGHT 2592u
#define MOSAIC_BYTES (WIDTH * HEIGHT)          // 11,943,936: 8 bits a pixel
#define PLANE_W (WIDTH / 2)
#define PLANE_H (HEIGHT / 2)
#define PLANE_BYTES (PLANE_W * PLANE_H)        // 2,985,984
#define RAW10_FRAME_BYTES (WIDTH * HEIGHT * 10u / 8u)
#define HEADER_BYTES 16
#define RUN_QUALITY 90

static const char *PLANE_NAMES[4] = {"R", "Gr", "Gb", "B"};

// Every RESULT line, kept so the summary can be printed again after the run: a reset
// re-enumerates the USB Serial/JTAG port and the host's terminal drops.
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

// Load the mosaic from its partition; false (and a synthetic mosaic) if it holds none.
static bool load_mosaic(uint8_t *mosaic)
{
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "mosaic");
    uint8_t header[HEADER_BYTES] = {0};
    if (part && esp_partition_read(part, 0, header, sizeof(header)) == ESP_OK &&
        memcmp(header, "P4MOSAIC", 8) == 0) {
        uint32_t w, h;
        memcpy(&w, header + 8, 4);
        memcpy(&h, header + 12, 4);
        if (w == WIDTH && h == HEIGHT) {
            int64_t t0 = esp_timer_get_time();
            ESP_ERROR_CHECK(esp_partition_read(part, HEADER_BYTES, mosaic, MOSAIC_BYTES));
            printf("mosaic: read from flash in %.0f ms\n",
                   (esp_timer_get_time() - t0) / 1000.0);
            return true;
        }
    }
    // Smooth gradients with a fine texture: sizes from this say nothing about real imagery.
    for (unsigned y = 0; y < HEIGHT; y++) {
        for (unsigned x = 0; x < WIDTH; x++) {
            unsigned v = (x * 255u / WIDTH + y * 255u / HEIGHT) / 2u;
            v += ((x * 2654435761u ^ y * 40503u) >> 28) & 0x0f;
            mosaic[y * WIDTH + x] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
    return false;
}

// Split one row parity of the mosaic into its two planes in one pass: parity 0 gives R (even
// columns) and Gr (odd), parity 1 gives Gb and B. Each row is copied to an internal-SRAM line
// buffer, de-interleaved there 8 bytes at a time, and copied out as two plane rows, so PSRAM
// sees only sequential bursts. The first version (one plane per pass, byte-wise stride-2
// reads straight from PSRAM) took 613 ms a frame on 2026-12-19, against 84 ms to encode.
static uint32_t s_line[WIDTH / 4];
static uint32_t s_even[PLANE_W / 4];
static uint32_t s_odd[PLANE_W / 4];
// Where split_pair's time goes: the row copy in from PSRAM, the de-interleave in SRAM, and
// the two plane rows copied out to PSRAM.
static int64_t s_split_in_us, s_split_deint_us, s_split_out_us;

static void split_pair(const uint8_t *mosaic, uint8_t *even_plane, uint8_t *odd_plane,
                       unsigned parity)
{
    for (unsigned y = 0; y < PLANE_H; y++) {
        int64_t t0 = esp_timer_get_time();
        memcpy(s_line, mosaic + (2u * y + parity) * WIDTH, WIDTH);
        int64_t t1 = esp_timer_get_time();
        for (unsigned x = 0; x < PLANE_W / 4; x++) {
            uint32_t w0 = s_line[2 * x], w1 = s_line[2 * x + 1];  // bytes 0-3, 4-7
            s_even[x] = (w0 & 0xffu) | ((w0 >> 8) & 0xff00u) | ((w1 & 0xffu) << 16) |
                        ((w1 << 8) & 0xff000000u);
            s_odd[x] = ((w0 >> 8) & 0xffu) | ((w0 >> 16) & 0xff00u) | ((w1 << 8) & 0xff0000u) |
                       (w1 & 0xff000000u);
        }
        int64_t t2 = esp_timer_get_time();
        memcpy(even_plane + y * PLANE_W, s_even, PLANE_W);
        memcpy(odd_plane + y * PLANE_W, s_odd, PLANE_W);
        s_split_in_us += t1 - t0;
        s_split_deint_us += t2 - t1;
        s_split_out_us += esp_timer_get_time() - t2;
    }
}

// Count plane pixels that do not match the mosaic, sampling every 97th, as a check on the
// de-interleave.
static unsigned check_pair(const uint8_t *mosaic, const uint8_t *even_plane,
                           const uint8_t *odd_plane, unsigned parity)
{
    unsigned bad = 0;
    for (size_t i = 0; i < PLANE_BYTES; i += 97) {
        size_t y = i / PLANE_W, x = i % PLANE_W;
        const uint8_t *row = mosaic + (2u * y + parity) * WIDTH;
        bad += even_plane[i] != row[2 * x];
        bad += odd_plane[i] != row[2 * x + 1];
    }
    return bad;
}

// Switch the card on gently. Turning FET1 fully on at once into an uncharged card tripped
// the brownout detector on every warm boot (p4-local, 2026-12-19: 234 resets, one every
// 2.52 s, at the moment the card came back on). So the gate is pulsed: first the shortest
// pulses two GPIO writes make, then pulses lengthening to 8 us, each followed by a gap for
// the 3.3 V rail to recover, about 60 ms in all, before it is held on.
static void card_soft_on(void)
{
    for (unsigned i = 0; i < 2000; i++) {
        gpio_set_level(PIN_CARD_PWR, 0);
        gpio_set_level(PIN_CARD_PWR, 1);
        esp_rom_delay_us(20);
    }
    for (unsigned us = 1; us <= 8; us++) {
        for (unsigned i = 0; i < 50; i++) {
            gpio_set_level(PIN_CARD_PWR, 0);
            esp_rom_delay_us(us);
            gpio_set_level(PIN_CARD_PWR, 1);
            esp_rom_delay_us(20);
        }
    }
    gpio_set_level(PIN_CARD_PWR, 0);
}

static void power_cycle_card(sd_pwr_ctrl_handle_t pwr)
{
    // VO4 to 3.3 V first, so GPIO45 high really turns the P-FET off; then the card off for
    // 1 s with its lines driven low.
    ESP_ERROR_CHECK(sd_pwr_ctrl_set_io_voltage(pwr, 3300));
    vTaskDelay(pdMS_TO_TICKS(10));
    static const gpio_num_t sd_pins[] = {GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_39,
                                         GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};
    const size_t n = sizeof(sd_pins) / sizeof(sd_pins[0]);
    gpio_reset_pin(PIN_CARD_PWR);
    gpio_set_direction(PIN_CARD_PWR, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_CARD_PWR, 1);
    for (size_t i = 0; i < n; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
        gpio_set_direction(sd_pins[i], GPIO_MODE_OUTPUT);
        gpio_set_level(sd_pins[i], 0);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    for (size_t i = 0; i < n; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
    }
    card_soft_on();
    vTaskDelay(pdMS_TO_TICKS(100));
}

static sdmmc_card_t *mount_sdr50(sd_pwr_ctrl_handle_t pwr)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_SDR50;
    // Keep SDMMC_HOST_FLAG_DEINIT_ARG from the default; clear only what is not used.
    host.flags &= ~(SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    host.pwr_ctrl_handle = pwr;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    // The default P4 slot config names GPIO45-48 as data lines 4-7; GPIO45 is card power.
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
        return NULL;
    }
    // A 16-beat SD DMA burst: IDF's P4 driver leaves FIFOTH at reset (single-beat), which held
    // writes near 11 MB/s; ../p4-sd-bench/README.md has the measurements.
    SDMMC.fifoth.tx_wmark = 256;
    SDMMC.fifoth.dma_multiple_transaction_size = 3;
    record("card: name=%s real_freq_khz=%d uhs1=%d fifoth=0x%08lx bmod=0x%08lx",
           card->cid.name, card->real_freq_khz, card->is_uhs1, (unsigned long)SDMMC.fifoth.val,
           (unsigned long)SDMMC.bmod.val);
    return card;
}

static bool write_file(const char *path, const uint8_t *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        return false;
    }
    bool ok = write(fd, data, len) == (ssize_t)len;
    fsync(fd);
    close(fd);
    return ok;
}

// The pipeline: SLOTS frame buffers, each holding a frame's four encoded planes, passed
// from the encoding core to a writer task on the other core through two queues.
#define SLOTS 2
#define SLOT_BYTES (5500u * 1024u)  // a quality-90 frame was 4.8 MB on 2026-12-19
#define SLOT_ALIGN 128u             // each plane's JPEG starts on a cache line
#define RUN_FRAMES 30

typedef struct {
    uint8_t *buf;
    size_t cap;
    int frame;
    size_t off[4];
    uint32_t len[4];
} slot_t;

static slot_t s_slots[SLOTS];
static QueueHandle_t s_free_q, s_full_q;
static SemaphoreHandle_t s_writer_done;
static int64_t s_write_us, s_worst_write_us;
static uint64_t s_bytes_written;
static int s_frames_written;
static const char *s_write_failure;

static void writer_task(void *arg)
{
    (void)arg;
    char path[40];
    for (;;) {
        int i;
        xQueueReceive(s_full_q, &i, portMAX_DELAY);
        if (i < 0) {
            break;
        }
        slot_t *sl = &s_slots[i];
        int64_t t0 = esp_timer_get_time();
        for (int p = 0; p < 4 && !s_write_failure; p++) {
            snprintf(path, sizeof(path), MOUNT_POINT "/f%02d_%s.jpg", sl->frame, PLANE_NAMES[p]);
            if (!write_file(path, sl->buf + sl->off[p], sl->len[p])) {
                s_write_failure = "write";
            }
            s_bytes_written += sl->len[p];
        }
        int64_t w_us = esp_timer_get_time() - t0;
        printf("  frame %02d written in %.1f ms\n", sl->frame, w_us / 1000.0);
        s_write_us += w_us;
        s_worst_write_us = w_us > s_worst_write_us ? w_us : s_worst_write_us;
        s_frames_written++;
        xQueueSend(s_free_q, &i, portMAX_DELAY);
    }
    xSemaphoreGive(s_writer_done);
    vTaskDelete(NULL);
}

void app_main(void)
{
    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = SD_IO_LDO_CHAN};
    sd_pwr_ctrl_handle_t pwr = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr));
    power_cycle_card(pwr);

    uint8_t *mosaic = heap_caps_malloc(MOSAIC_BYTES, MALLOC_CAP_SPIRAM);
    jpeg_encode_memory_alloc_cfg_t in_cfg = {.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER};
    jpeg_encode_memory_alloc_cfg_t out_cfg = {.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
    size_t plane_cap = 0, out_cap = 0;
    uint8_t *planes[2] = {jpeg_alloc_encoder_mem(PLANE_BYTES, &in_cfg, &plane_cap),
                          jpeg_alloc_encoder_mem(PLANE_BYTES, &in_cfg, &plane_cap)};
    uint8_t *out = jpeg_alloc_encoder_mem(PLANE_BYTES, &out_cfg, &out_cap);
    if (!mosaic || !planes[0] || !planes[1] || !out) {
        ESP_LOGE(TAG, "no PSRAM for the mosaic, a plane and its JPEG");
        return;
    }
    bool real = load_mosaic(mosaic);
    record("mosaic: %ux%u RGGB 8-bit, source=%s", WIDTH, HEIGHT,
           real ? "flash partition (make_mosaic.py)" : "synthetic (sizes not meaningful)");

    jpeg_encoder_handle_t enc = NULL;
    jpeg_encode_engine_cfg_t eng_cfg = {.timeout_ms = 5000};
    ESP_ERROR_CHECK(jpeg_new_encoder_engine(&eng_cfg, &enc));
    jpeg_encode_cfg_t cfg = {
        .width = PLANE_W,
        .height = PLANE_H,
        .src_type = JPEG_ENCODE_IN_FORMAT_GRAY,
        .sub_sample = JPEG_DOWN_SAMPLING_GRAY,
    };

    // Quality sweep, one frame: per-plane sizes, split and encode times.
    static const int qualities[] = {95, 90, 85, 75};
    unsigned split_bad = 0;
    for (size_t qi = 0; qi < sizeof(qualities) / sizeof(qualities[0]); qi++) {
        cfg.image_quality = qualities[qi];
        uint32_t sizes[4] = {0};
        int64_t split_us = 0, enc_us = 0;
        esp_err_t err = ESP_OK;
        for (unsigned parity = 0; parity < 2 && err == ESP_OK; parity++) {
            int64_t t0 = esp_timer_get_time();
            split_pair(mosaic, planes[0], planes[1], parity);
            split_us += esp_timer_get_time() - t0;
            if (qi == 0) {
                split_bad += check_pair(mosaic, planes[0], planes[1], parity);
            }
            for (unsigned c = 0; c < 2 && err == ESP_OK; c++) {
                int64_t t1 = esp_timer_get_time();
                err = jpeg_encoder_process(enc, &cfg, planes[c], PLANE_BYTES, out, out_cap,
                                           &sizes[2 * parity + c]);
                enc_us += esp_timer_get_time() - t1;
            }
        }
        if (err != ESP_OK) {
            record("RESULT test=\"quality %d\" encode_failed=%s", qualities[qi],
                   esp_err_to_name(err));
            continue;
        }
        uint32_t total = sizes[0] + sizes[1] + sizes[2] + sizes[3];
        record("RESULT test=\"quality %d\" R=%lu Gr=%lu Gb=%lu B=%lu frame_bytes=%lu "
               "raw10_ratio=%.2f split_ms=%.1f encode_ms=%.1f",
               qualities[qi], (unsigned long)sizes[0], (unsigned long)sizes[1],
               (unsigned long)sizes[2], (unsigned long)sizes[3], (unsigned long)total,
               (double)RAW10_FRAME_BYTES / total, split_us / 1000.0, enc_us / 1000.0);
    }
    record("RESULT test=\"split check\" sampled_pixels_wrong=%u", split_bad);
    // Four sweep frames were split; per frame:
    record("RESULT test=\"split breakdown, per frame\" copy_in_ms=%.1f deinterleave_ms=%.1f "
           "copy_out_ms=%.1f",
           s_split_in_us / 4000.0, s_split_deint_us / 4000.0, s_split_out_us / 4000.0);

    // RUN_FRAMES frames at RUN_QUALITY, pipelined: this core splits and encodes a frame into a
    // free slot while a writer task on the other core writes the previous one's four planes to
    // SD. Two slots is what PSRAM holds beside the mosaic and the two plane buffers. The
    // serial version spent 422 ms splitting, 81 encoding and ~300 writing a clean frame, and
    // one card stall (2.7 s, then 1.8 s) took ten frames to 0.91 fps.
    sdmmc_card_t *card = mount_sdr50(pwr);
    if (card) {
        heap_caps_free(out);
        jpeg_encode_memory_alloc_cfg_t slot_cfg = {.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
        for (int i = 0; i < SLOTS; i++) {
            size_t cap = 0;
            s_slots[i].buf = jpeg_alloc_encoder_mem(SLOT_BYTES, &slot_cfg, &cap);
            s_slots[i].cap = cap;
            if (!s_slots[i].buf) {
                record("RESULT test=\"pipeline\" failed=\"no PSRAM for slot %d\"", i);
                card = NULL;
            }
        }
    }
    if (card) {
        cfg.image_quality = RUN_QUALITY;
        s_free_q = xQueueCreate(SLOTS, sizeof(int));
        s_full_q = xQueueCreate(SLOTS, sizeof(int));
        s_writer_done = xSemaphoreCreateBinary();
        for (int i = 0; i < SLOTS; i++) {
            xQueueSend(s_free_q, &i, 0);
        }
        xTaskCreatePinnedToCore(writer_task, "sd_writer", 6144, NULL, 5, NULL, 1);

        int64_t run0 = esp_timer_get_time();
        int64_t wait_us = 0, compute_us = 0, worst_compute_us = 0;
        const char *failure = NULL;
        int frames = 0;
        for (int f = 0; f < RUN_FRAMES && !failure; f++) {
            int i;
            int64_t w0 = esp_timer_get_time();
            xQueueReceive(s_free_q, &i, portMAX_DELAY);
            int64_t c0 = esp_timer_get_time();
            wait_us += c0 - w0;
            slot_t *sl = &s_slots[i];
            sl->frame = f;
            size_t off = 0;
            for (unsigned parity = 0; parity < 2 && !failure; parity++) {
                split_pair(mosaic, planes[0], planes[1], parity);
                for (unsigned c = 0; c < 2; c++) {
                    int p = 2 * parity + c;
                    uint32_t size = 0;
                    if (off >= sl->cap ||
                        jpeg_encoder_process(enc, &cfg, planes[c], PLANE_BYTES, sl->buf + off,
                                             sl->cap - off, &size) != ESP_OK) {
                        failure = "encode (or the slot is full)";
                        break;
                    }
                    sl->off[p] = off;
                    sl->len[p] = size;
                    off = (off + size + SLOT_ALIGN - 1) / SLOT_ALIGN * SLOT_ALIGN;
                }
            }
            int64_t c_us = esp_timer_get_time() - c0;
            compute_us += c_us;
            worst_compute_us = c_us > worst_compute_us ? c_us : worst_compute_us;
            if (failure) {
                break;
            }
            xQueueSend(s_full_q, &i, portMAX_DELAY);
            frames++;
        }
        int stop = -1;
        xQueueSend(s_full_q, &stop, portMAX_DELAY);
        xSemaphoreTake(s_writer_done, portMAX_DELAY);
        int64_t run_us = esp_timer_get_time() - run0;

        if (failure || s_write_failure) {
            record("RESULT test=\"pipeline\" frames=%d failed=%s", frames,
                   failure ? failure : s_write_failure);
        }
        if (frames > 0) {
            record("RESULT test=\"pipelined run, quality %d\" frames=%d fps=%.2f "
                   "compute_ms_mean=%.1f compute_ms_max=%.1f wait_for_slot_ms_total=%.0f "
                   "write_ms_mean=%.1f write_ms_max=%.1f bytes_per_frame=%llu",
                   RUN_QUALITY, frames, 1e6 * frames / run_us, compute_us / 1000.0 / frames,
                   worst_compute_us / 1000.0, wait_us / 1000.0,
                   s_write_us / 1000.0 / s_frames_written, s_worst_write_us / 1000.0,
                   (unsigned long long)(s_bytes_written / (s_frames_written ? s_frames_written : 1)));
        }
        // Frame 0's four planes stay on the card (f00_R.jpg ... f00_B.jpg) to be looked at.
        char path[40];
        for (int f = 1; f < frames; f++) {
            for (int p = 0; p < 4; p++) {
                snprintf(path, sizeof(path), MOUNT_POINT "/f%02d_%s.jpg", f, PLANE_NAMES[p]);
                unlink(path);
            }
        }
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
    }

    for (unsigned n = 1;; n++) {
        printf("\n--- jpeg_bench summary (done; repeat %u, every 5 s) ---\n", n);
        for (int i = 0; i < s_nlines; i++) {
            printf("%s\n", s_lines[i]);
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
