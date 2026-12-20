// Per-plane JPEG on the Olimex ESP32-P4-DevKit: can full-resolution IMX708 frames be stored
// as four grayscale JPEGs, one per Bayer plane, fast enough and small enough?
//
// Takes an 8-bit RGGB 4608x2592 mosaic (from the mosaic partition, written by make_mosaic.py,
// or synthetic if that is empty), splits it into its four 2304x1296 planes on the CPU, and
// encodes each with the hardware JPEG encoder as GRAY. First a quality sweep on one frame
// (sizes and times), then a capture run against a simulated camera: frames arrive at a fixed
// period, are split and encoded on one core into a ring of encoded bytes, and are written to
// the SD card at UHS-I SDR50 through FAT by a task on the other core. README.md says why.

#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>

#include "driver/gpio.h"
#include "driver/jpeg_encode.h"
#include "driver/sdmmc_host.h"
#include "esp_cache.h"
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
static char s_lines[MAX_LINES][512];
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

// Split one plane out of the mosaic: plane 0 is R (even rows, even columns), 1 Gr (even rows,
// odd columns), 2 Gb (odd rows, even columns), 3 B. Each mosaic row is copied to an
// internal-SRAM line buffer, its plane's bytes picked out there 8 at a time, and the plane
// row copied out, so PSRAM sees only sequential bursts. One plane at a time needs one plane
// buffer, not two, which leaves PSRAM for a third frame in flight; the price is reading each
// mosaic row twice. Measured history: one plane per pass, byte-wise stride-2 reads straight
// from PSRAM, 613 ms a frame; both planes of a row parity per pass through the line buffer,
// 422 ms (copy in 122, de-interleave 185, copy out 121), on 2026-12-19.
static uint32_t s_line[WIDTH / 4];
static uint32_t s_prow[PLANE_W / 4];
// Where split_plane's time goes: the row copy in from PSRAM, the de-interleave in SRAM, and
// the plane row copied out to PSRAM.
static int64_t s_split_in_us, s_split_deint_us, s_split_out_us;

static void split_plane(const uint8_t *mosaic, uint8_t *plane, unsigned p)
{
    const unsigned parity = p >> 1, shift = (p & 1) * 8;
    for (unsigned y = 0; y < PLANE_H; y++) {
        int64_t t0 = esp_timer_get_time();
        memcpy(s_line, mosaic + (2u * y + parity) * WIDTH, WIDTH);
        int64_t t1 = esp_timer_get_time();
        for (unsigned x = 0; x < PLANE_W / 4; x++) {
            uint32_t w0 = s_line[2 * x] >> shift, w1 = s_line[2 * x + 1] >> shift;
            s_prow[x] = (w0 & 0xffu) | ((w0 >> 8) & 0xff00u) | ((w1 & 0xffu) << 16) |
                        ((w1 << 8) & 0xff000000u);
        }
        int64_t t2 = esp_timer_get_time();
        memcpy(plane + y * PLANE_W, s_prow, PLANE_W);
        s_split_in_us += t1 - t0;
        s_split_deint_us += t2 - t1;
        s_split_out_us += esp_timer_get_time() - t2;
    }
}

// Count plane pixels that do not match the mosaic, sampling every 97th, as a check on the
// de-interleave.
static unsigned check_plane(const uint8_t *mosaic, const uint8_t *plane, unsigned p)
{
    unsigned bad = 0;
    for (size_t i = 0; i < PLANE_BYTES; i += 97) {
        size_t y = i / PLANE_W, x = i % PLANE_W;
        bad += plane[i] != mosaic[(2u * y + (p >> 1)) * WIDTH + 2 * x + (p & 1)];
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

// Mount at UHS-I SDR50 (100 MHz, 1.8 V), or with uhs1 false at high speed (40 MHz, 3.3 V).
static sdmmc_card_t *mount_card(sd_pwr_ctrl_handle_t pwr, bool uhs1)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = uhs1 ? SDMMC_FREQ_SDR50 : SDMMC_FREQ_HIGHSPEED;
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
    if (uhs1) {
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
        record("RESULT mount_failed=%s mode=%s", esp_err_to_name(err),
               uhs1 ? "SDR50" : "high speed");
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

// The capture pipeline. Frames "arrive" from a simulated camera at a fixed period into the one
// mosaic buffer; this core splits and encodes each frame's four planes into a ring of encoded
// bytes, and a writer task on the other core writes them to SD as four files. The ring takes
// whatever PSRAM is left, and frames take whatever room they need, so a frame bigger than
// the test still's (real sensor planes will compress worse) only costs ring space. A frame is
// lost if it can't start before the next one lands (dropped), or if its last plane isn't split
// by then (overrun): with one mosaic buffer, the next frame overwrites it.
// How the writer stores frames:
//  - FILES: four files a frame, one JPEG each, each closed with an fsync;
//  - FRAME_FILE: one file a frame, its four planes in a row, one fsync;
//  - STREAM: one file for the whole run, allocated on the card before it starts, planes
//    written into it in order with no FAT update until the end.
// In FRAME_FILE and STREAM each plane is a 128-byte header, its JPEG and padding to the next
// 512-byte boundary, and a stream ends with an end record: README.md, "The stream format",
// and split_stream.py, which reads one.
typedef enum { WRITE_FILES, WRITE_FRAME_FILE, WRITE_STREAM } write_mode_t;
static const char *WRITE_MODE_NAMES[] = {"four files a frame", "one file a frame",
                                         "one preallocated stream"};
typedef struct {
    unsigned period_ms;
    int frames;
    char tag;  // the file-name prefix for this phase
    write_mode_t mode;
} phase_t;
// Every 2.5 s, a frame's split and encode (about 0.7 s) are done before its write starts,
// so those phases time the card and filesystem alone; every 1 s, writing overlaps the next
// frame's split, and both share PSRAM.
static const phase_t PHASES[] = {
    {1000, 300, 'a', WRITE_STREAM},
    {750, 200, 'b', WRITE_STREAM},
};
#define STREAM_BYTES_PER_FRAME (6u * 1024u * 1024u)  // preallocated; quality 90 was 4.8 MB

// Each plane's place in the ring, and its length as written (header, JPEG, padding), is a
// whole number of 512-byte sectors: a write that starts part-way into a sector makes FatFs
// read and rewrite that sector on its own, and hands the SD host the rest from an address
// that is not cache-line aligned, which the host then copies through a bounce buffer a
// sector at a time. (Unpadded, one file a frame and the stream wrote 1.2-1.3 s a frame
// against 0.8 s for four files a frame, on 2026-12-19.)
#define RING_ALIGN 512u
#define PLANE_HEADER 128u                      // the plane header, one cache line before it
#define PLANE_OUT_MIN (PLANE_BYTES * 3u / 4u)  // contiguous room asked for before an encode
#define RUN_DIR MOUNT_POINT "/p4run"

typedef struct {
    int frame;   // -1 stops the writer
    int plane;
    size_t off;  // the plane's place in the ring: its header, then its JPEG
    uint32_t len;  // the JPEG's length
    size_t end;  // where the ring's free space starts once this plane is written
    size_t span; // ring bytes this plane holds until then
} rec_t;

static uint8_t *s_ring;
static size_t s_ring_cap;
static size_t s_head;                 // producer only: where the next plane goes
static size_t s_tail;                 // the start of the oldest plane not yet written
static int s_in_flight;               // planes encoded and not yet written
static size_t s_used, s_peak_used;    // ring bytes held, and the most at once
static int s_frames_held, s_peak_frames_held;
static portMUX_TYPE s_ring_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_space;     // given each time the writer frees a plane
static QueueHandle_t s_rec_q;
static SemaphoreHandle_t s_writer_done;
static char s_tag;
static write_mode_t s_mode;
static int s_fd = -1;  // FRAME_FILE: this frame's file; STREAM: the run's

// Writer statistics, per phase.
static int64_t s_write_us, s_worst_write_us;
static uint64_t s_bytes_written;
static int s_frames_written;
static const char *s_write_failure;

static void ring_reset(void)
{
    s_head = s_tail = 0;
    s_in_flight = 0;
    s_used = s_peak_used = 0;
    s_frames_held = s_peak_frames_held = 0;
}

// Find room for one plane's JPEG: at least PLANE_OUT_MIN contiguous bytes. Returns the offset
// and sets *room to the contiguous bytes there; blocks until the writer frees enough.
static size_t ring_reserve(size_t *room, int64_t *wait_us)
{
    for (;;) {
        size_t off = SIZE_MAX, avail = 0;
        taskENTER_CRITICAL(&s_ring_mux);
        if (s_in_flight == 0) {
            s_head = s_tail = 0;
            off = 0;
            avail = s_ring_cap;
        } else if (s_head > s_tail) {
            // Held: [tail, head). Free: [head, cap) and [0, tail).
            if (s_ring_cap - s_head >= PLANE_OUT_MIN) {
                off = s_head;
                avail = s_ring_cap - s_head;
            } else if (s_tail >= PLANE_OUT_MIN) {
                off = 0;
                avail = s_tail;
            }
        } else if (s_tail - s_head >= PLANE_OUT_MIN) {
            // Wrapped (or full when head == tail): free is [head, tail).
            off = s_head;
            avail = s_tail - s_head;
        }
        taskEXIT_CRITICAL(&s_ring_mux);
        if (off != SIZE_MAX) {
            *room = avail / RING_ALIGN * RING_ALIGN;
            return off;
        }
        int64_t t0 = esp_timer_get_time();
        xSemaphoreTake(s_space, portMAX_DELAY);
        *wait_us += esp_timer_get_time() - t0;
    }
}

static void ring_push(rec_t *r, bool first_plane)
{
    size_t aligned = (PLANE_HEADER + r->len + RING_ALIGN - 1) / RING_ALIGN * RING_ALIGN;
    r->end = r->off + aligned;
    taskENTER_CRITICAL(&s_ring_mux);
    // A plane placed at 0 after a wrap also holds the gap it skipped at the ring's end.
    r->span = aligned + (r->off < s_head ? s_ring_cap - s_head : 0);
    s_head = r->end;
    s_in_flight++;
    s_used += r->span;
    s_peak_used = s_used > s_peak_used ? s_used : s_peak_used;
    if (first_plane) {
        s_frames_held++;
        s_peak_frames_held =
            s_frames_held > s_peak_frames_held ? s_frames_held : s_peak_frames_held;
    }
    taskEXIT_CRITICAL(&s_ring_mux);
    xQueueSend(s_rec_q, r, portMAX_DELAY);
}

static void ring_free(const rec_t *r)
{
    taskENTER_CRITICAL(&s_ring_mux);
    s_tail = r->end;
    s_in_flight--;
    s_used -= r->span;
    if (r->plane == 3) {
        s_frames_held--;
    }
    taskEXIT_CRITICAL(&s_ring_mux);
    xSemaphoreGive(s_space);
}

static void writer_task(void *arg)
{
    (void)arg;
    char path[48];
    int64_t frame_us = 0;
    for (;;) {
        rec_t r;
        xQueueReceive(s_rec_q, &r, portMAX_DELAY);
        if (r.frame < 0) {
            break;
        }
        int64_t t0 = esp_timer_get_time();
        const uint8_t *hdr = s_ring + r.off;
        if (s_write_failure) {
            // keep freeing the ring so the producer can finish
        } else if (s_mode == WRITE_FILES) {
            snprintf(path, sizeof(path), RUN_DIR "/%c%03d_%s.jpg", s_tag, r.frame,
                     PLANE_NAMES[r.plane]);
            if (!write_file(path, hdr + PLANE_HEADER, r.len)) {
                s_write_failure = "write";
            }
        } else {
            if (s_mode == WRITE_FRAME_FILE && r.plane == 0) {
                snprintf(path, sizeof(path), RUN_DIR "/%c%03d.p4f", s_tag, r.frame);
                s_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            }
            size_t n = (PLANE_HEADER + r.len + RING_ALIGN - 1) / RING_ALIGN * RING_ALIGN;
            if (s_fd < 0 || write(s_fd, hdr, n) != (ssize_t)n) {
                s_write_failure = "write";
            }
            if (s_mode == WRITE_FRAME_FILE && r.plane == 3 && s_fd >= 0) {
                fsync(s_fd);
                close(s_fd);
                s_fd = -1;
            }
        }
        s_bytes_written += r.len;
        frame_us += esp_timer_get_time() - t0;
        ring_free(&r);
        if (r.plane == 3) {
            printf("  %c%03d written in %.1f ms, ring %.1f MB\n", s_tag, r.frame,
                   frame_us / 1000.0, s_used / 1e6);
            s_write_us += frame_us;
            s_worst_write_us = frame_us > s_worst_write_us ? frame_us : s_worst_write_us;
            s_frames_written++;
            frame_us = 0;
        }
    }
    xSemaphoreGive(s_writer_done);
    vTaskDelete(NULL);
}

// Delete every file in RUN_DIR except those starting with keep (NULL: all of them).
static void clean_run_dir(const char *keep)
{
    DIR *d = opendir(RUN_DIR);
    if (!d) {
        return;
    }
    char path[300];
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (keep && strncmp(e->d_name, keep, strlen(keep)) == 0) {
            continue;
        }
        snprintf(path, sizeof(path), RUN_DIR "/%s", e->d_name);
        unlink(path);
    }
    closedir(d);
}

static void run_phase(const phase_t *ph, jpeg_encoder_handle_t enc, jpeg_encode_cfg_t *cfg,
                      const uint8_t *mosaic, uint8_t *plane)
{
    ring_reset();
    s_tag = ph->tag;
    s_mode = ph->mode;
    s_write_failure = NULL;
    int64_t prealloc_us = 0;
    if (ph->mode == WRITE_STREAM) {
        char path[48];
        snprintf(path, sizeof(path), RUN_DIR "/%c.p4s", ph->tag);
        // Allocate the whole file before the run by writing its last byte, so FAT's cluster
        // chain is written now and the run's writes touch only data. (IDF's
        // esp_vfs_fat_create_contiguous_file needs FatFs's f_expand, which IDF v6.1.1 builds
        // with FF_USE_EXPAND 0, so it does not link.) On a card with its free space in one
        // run, FatFs hands out the clusters in order.
        int64_t t0 = esp_timer_get_time();
        off_t size = (off_t)ph->frames * STREAM_BYTES_PER_FRAME;
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        bool ok = fd >= 0 && lseek(fd, size - 1, SEEK_SET) == size - 1 && write(fd, "", 1) == 1;
        if (fd >= 0) {
            ok = fsync(fd) == 0 && ok;
            close(fd);
        }
        prealloc_us = esp_timer_get_time() - t0;
        // Reopened without O_TRUNC, which would give the clusters back; writes start at 0.
        s_fd = ok ? open(path, O_WRONLY) : -1;
        if (s_fd < 0) {
            record("RESULT test=\"%c: stream\" failed=\"preallocate\"", ph->tag);
            return;
        }
    }
    s_write_us = s_worst_write_us = 0;
    s_bytes_written = 0;
    s_frames_written = 0;
    xTaskCreatePinnedToCore(writer_task, "sd_writer", 6144, NULL, 5, NULL, 1);

    const int64_t period_us = ph->period_ms * 1000LL;
    int64_t t_start = esp_timer_get_time();
    int64_t compute_us = 0, worst_compute_us = 0, wait_us = 0, worst_wait_us = 0;
    int64_t worst_start_late_us = 0;
    int processed = 0, dropped = 0, overrun = 0;
    const char *failure = NULL;
    for (int f = 0; f < ph->frames && !failure; f++) {
        const int64_t arrival = t_start + f * period_us;
        int64_t now = esp_timer_get_time();
        while (now < arrival) {
            vTaskDelay(1);
            now = esp_timer_get_time();
        }
        if (now >= arrival + period_us) {
            dropped++;
            printf("  %c%03d dropped: ready %.0f ms after it arrived\n", ph->tag, f,
                   (now - arrival) / 1000.0);
            continue;
        }
        worst_start_late_us =
            now - arrival > worst_start_late_us ? now - arrival : worst_start_late_us;
        int64_t c0 = now, frame_wait_us = 0, split_done = 0;
        for (unsigned p = 0; p < 4 && !failure; p++) {
            split_plane(mosaic, plane, p);
            split_done = esp_timer_get_time();
            rec_t r = {.frame = f, .plane = (int)p};
            size_t room = 0;
            r.off = ring_reserve(&room, &frame_wait_us);
            if (jpeg_encoder_process(enc, cfg, plane, PLANE_BYTES,
                                     s_ring + r.off + PLANE_HEADER, room - PLANE_HEADER,
                                     &r.len) != ESP_OK) {
                failure = "encode";
                break;
            }
            uint32_t *hdr = (uint32_t *)(s_ring + r.off);
            memset(hdr, 0, PLANE_HEADER);
            memcpy(hdr, "P4PL", 4);
            hdr[1] = (uint32_t)f;
            hdr[2] = p;
            hdr[3] = r.len;
            // The SD host reads the ring by DMA, so the header goes out of the cache now.
            esp_cache_msync(hdr, PLANE_HEADER, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
            ring_push(&r, p == 0);
        }
        if (split_done >= arrival + period_us) {
            overrun++;
            printf("  %c%03d overrun: split done %.0f ms after the next frame landed\n",
                   ph->tag, f, (split_done - arrival - period_us) / 1000.0);
        }
        int64_t c_us = esp_timer_get_time() - c0 - frame_wait_us;
        compute_us += c_us;
        worst_compute_us = c_us > worst_compute_us ? c_us : worst_compute_us;
        wait_us += frame_wait_us;
        worst_wait_us = frame_wait_us > worst_wait_us ? frame_wait_us : worst_wait_us;
        processed++;
    }
    rec_t stop = {.frame = -1};
    xQueueSend(s_rec_q, &stop, portMAX_DELAY);
    xSemaphoreTake(s_writer_done, portMAX_DELAY);
    int64_t run_us = esp_timer_get_time() - t_start;
    if (s_fd >= 0 && s_mode == WRITE_STREAM) {
        // End record: a header with magic "P4EN" and the frame count, padded to 512 bytes.
        // The preallocated clusters past it can hold an earlier run's planes, headers and all.
        static uint32_t end_rec[RING_ALIGN / 4];
        memset(end_rec, 0, sizeof(end_rec));
        memcpy(end_rec, "P4EN", 4);
        end_rec[1] = (uint32_t)s_frames_written;
        if (write(s_fd, end_rec, sizeof(end_rec)) != (ssize_t)sizeof(end_rec)) {
            s_write_failure = "write";
        }
    }
    if (s_fd >= 0) {
        fsync(s_fd);
        close(s_fd);
        s_fd = -1;
    }

    if (failure || s_write_failure) {
        record("RESULT test=\"%c: capture\" failed=%s", ph->tag,
               failure ? failure : s_write_failure);
    }
    int written = s_frames_written ? s_frames_written : 1;
    record("RESULT test=\"%c: %s, camera every %u ms, quality %d\" prealloc_ms=%.0f "
           "offered=%d processed=%d "
           "dropped=%d overrun=%d written=%d fps_written=%.2f compute_ms_mean=%.1f "
           "compute_ms_max=%.1f ring_wait_ms_total=%.0f ring_wait_ms_max=%.0f "
           "start_late_ms_max=%.0f write_ms_mean=%.1f write_ms_max=%.1f bytes_per_frame=%llu "
           "ring_MB=%.1f ring_peak_MB=%.1f ring_peak_frames=%d",
           ph->tag, WRITE_MODE_NAMES[ph->mode], ph->period_ms, RUN_QUALITY,
           prealloc_us / 1000.0, ph->frames, processed, dropped, overrun,
           s_frames_written, 1e6 * s_frames_written / run_us,
           compute_us / 1000.0 / (processed ? processed : 1), worst_compute_us / 1000.0,
           wait_us / 1000.0, worst_wait_us / 1000.0, worst_start_late_us / 1000.0,
           s_write_us / 1000.0 / written, s_worst_write_us / 1000.0,
           (unsigned long long)(s_bytes_written / written), s_ring_cap / 1e6, s_peak_used / 1e6,
           s_peak_frames_held);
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
    uint8_t *plane = jpeg_alloc_encoder_mem(PLANE_BYTES, &in_cfg, &plane_cap);
    uint8_t *out = jpeg_alloc_encoder_mem(PLANE_BYTES, &out_cfg, &out_cap);
    if (!mosaic || !plane || !out) {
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
    const int nq = sizeof(qualities) / sizeof(qualities[0]);
    unsigned split_bad = 0;
    for (int qi = 0; qi < nq; qi++) {
        cfg.image_quality = qualities[qi];
        uint32_t sizes[4] = {0};
        int64_t split_us = 0, enc_us = 0;
        esp_err_t err = ESP_OK;
        for (unsigned p = 0; p < 4 && err == ESP_OK; p++) {
            int64_t t0 = esp_timer_get_time();
            split_plane(mosaic, plane, p);
            split_us += esp_timer_get_time() - t0;
            if (qi == 0) {
                split_bad += check_plane(mosaic, plane, p);
            }
            int64_t t1 = esp_timer_get_time();
            err = jpeg_encoder_process(enc, &cfg, plane, PLANE_BYTES, out, out_cap, &sizes[p]);
            enc_us += esp_timer_get_time() - t1;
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
    record("RESULT test=\"split breakdown, per frame\" copy_in_ms=%.1f deinterleave_ms=%.1f "
           "copy_out_ms=%.1f",
           s_split_in_us / 1000.0 / nq, s_split_deint_us / 1000.0 / nq,
           s_split_out_us / 1000.0 / nq);

    // A card that fails SDR50 (a SanDisk Extreme 256 GB failed every tuning read at 100 MHz,
    // 2026-12-19) is power-cycled back to 3.3 V signalling and tried at high speed.
    sdmmc_card_t *card = mount_card(pwr, true);
    if (!card) {
        power_cycle_card(pwr);
        card = mount_card(pwr, false);
    }
    if (card) {
        // The sweep's output buffer goes back to the heap; the ring takes what is left.
        heap_caps_free(out);
        size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
        size_t want = largest > 512u * 1024u ? largest - 512u * 1024u : 0;
        s_ring = want ? jpeg_alloc_encoder_mem(want, &out_cfg, &s_ring_cap) : NULL;
        if (!s_ring) {
            record("RESULT test=\"capture\" failed=\"no PSRAM for the ring (largest block %u)\"",
                   (unsigned)largest);
            card = NULL;
        }
    }
    if (card) {
        mkdir(RUN_DIR, 0775);
        clean_run_dir(NULL);
        cfg.image_quality = RUN_QUALITY;
        s_rec_q = xQueueCreate(16, sizeof(rec_t));
        s_space = xSemaphoreCreateCounting(1000, 0);
        s_writer_done = xSemaphoreCreateBinary();
        for (size_t i = 0; i < sizeof(PHASES) / sizeof(PHASES[0]); i++) {
            run_phase(&PHASES[i], enc, &cfg, mosaic, plane);
            while (xSemaphoreTake(s_space, 0) == pdTRUE) {
            }
        }
        // Phase a's files stay on the card to be looked at (split_stream.py reads a stream);
        // the other phases' are deleted.
        clean_run_dir("a");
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
