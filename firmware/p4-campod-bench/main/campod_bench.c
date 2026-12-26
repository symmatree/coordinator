// The campod capture path on the Olimex ESP32-P4-DevKit, end to end: the IMX708 at full
// resolution, one frame a second, each frame split into its four Bayer planes at 8 bits,
// encoded as grayscale JPEGs by the hardware encoder, and written to the SD card as one
// preallocated stream. README.md says why and what each number means.
//
// Memory: one RAW10 frame buffer (14.9 MB), one plane buffer (3 MB), and a ring of encoded
// planes in what PSRAM is left. One frame buffer is enough because at one frame a second the
// sensor sends a frame's lines in about 68 ms and is then silent for the rest of the second:
// the four planes have to be split out of the buffer before the next frame starts arriving
// into it. A frame whose split finishes later is counted as overrun.
//
// The middle of each capture is held on the PPS by trimming the frame length: pps_lock.h.

#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/isp.h"
#include "driver/jpeg_encode.h"
#include "driver/ledc.h"
#include "driver/mcpwm_cap.h"
#include "driver/sdmmc_host.h"
#include "driver/temperature_sensor.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_async_memcpy.h"
#include "esp_cache.h"
#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/mcpwm_ll.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "soc/isp_struct.h"
#include "soc/sdmmc_struct.h"

#include "base.h"
#include "can_bus.h"
#include "pps_lock.h"

static const char *TAG = "campod_bench";

// Board (Olimex ESP32-P4-DevKit Rev F): ../p4-imx708-bench/README.md for the camera,
// ../p4-sd-bench/README.md for the card.
#define CAM_SDA 7
#define CAM_SCL 8
#define MIPI_PHY_LDO_CHAN 3
#define MIPI_PHY_LDO_MV 2500
#define PIN_CARD_PWR GPIO_NUM_45
#define SD_IO_LDO_CHAN 4
#define MOUNT_POINT "/sd"

// Sensor: the Pi driver's full-resolution mode, from the regs partition (make_regs.py in
// ../p4-imx708-bench), and its control defaults; the frame length stretched to one second.
#define IMX708_ADDR 0x1A
#define REG_CHIP_ID 0x0016
#define REG_FRAME_COUNT 0x0005
#define REG_MODE_SELECT 0x0100
#define REG_SW_RESET 0x0103
#define REG_ORIENTATION 0x0101
#define REG_EXPOSURE 0x0202
#define REG_ANALOG_GAIN 0x0204
#define REG_DIGITAL_GAIN 0x020e
#define REG_FRAME_LENGTH 0x0340
#define REG_TEST_PATTERN 0x0600
#define WIDTH 4608u
#define HEIGHT 2592u
#define LINE_BYTES (WIDTH * 10u / 8u)
#define FRAME_BYTES (LINE_BYTES * HEIGHT)  // 14,929,920
// A line is line_length_pix 0x3d20 = 15648 pixel clocks at 595.2 MHz, 26.29 us, so a second
// is 38,037 lines; the 2592 active lines take 68 ms of it.
#define LINE_NS 26290u
#define FRAME_LINES_1S 38037u
#define READOUT_US (HEIGHT * LINE_NS / 1000u)
// Exposure as the campods run (containers/campod-camera: CAMPOD_STILL_MAX_EXPOSURE_US 1000,
// gain left to auto-exposure): the shutter pinned at 1 ms, 38 lines, and the analog gain set
// each frame from the last one's green median (black level 64) towards 256. IMX708 analog gain
// is 1024 / (1024 - code), code 112-960 (1.12x-16x).
#define EXPOSURE_LINES 38u
#define ANALOG_GAIN 112u
#define GAIN_CODE_MIN 112
#define GAIN_CODE_MAX 960
#define DIGITAL_GAIN 0x100u
#define LANE_MBPS 900
#define CSI_DT_RAW10 0x2b

// Planes and the capture run.
#define PLANE_W (WIDTH / 2)
#define PLANE_H (HEIGHT / 2)
#define PLANE_BYTES (PLANE_W * PLANE_H)  // 2,985,984

// What the coordinator can set over CAN. They hold until the pod restarts.
static volatile int32_t s_set_exposure = EXPOSURE_LINES, s_set_offset_us, s_set_quality = 90;
static volatile int32_t s_set_plane_min, s_set_mark;
static const pod_setting_t SETTINGS[] = {
    {"exposure_lines", &s_set_exposure, 1, 20000, EXPOSURE_LINES},
    {"lock_offset_us", &s_set_offset_us, -400000, 400000, 0},  // the capture's middle, after the pulse
    {"jpeg_quality", &s_set_quality, 10, 100, 90},
    // For testing. A plane's record is padded to at least this, for an aerial frame's load on the card.
    {"test_plane_bytes", &s_set_plane_min, 0, 2000000, 0},
    // Each frame painted a flat colour that says which it is: 200 + 40 (n % 16) of 1023.
    {"test_mark_frames", &s_set_mark, 0, 1, 0},
};
#define LOG_FLUSH_US 5000000  // a log record at most every 5 s, plus one at the end
#define PART_BYTES (120u * 8u * 1024u * 1024u)  // a file of the stream, reserved whole: 1,006,632,960
#define PART_SPARE (16u * 1024u * 1024u)        // a frame and its log no longer fit: on to the next

// The run's log: text lines, each "t=<us since boot> <text>", collected in RAM and written
// into the capture stream as P4LG records by the writer task, in order with the planes (the
// format is in ../p4-jpeg-bench/README.md, "The stream format"). No separate file while
// capturing: one sequential stream is what the card writes fastest. Lines from before the
// first recording starts go into its first log record.
#define LOG_BYTES 16384
static char s_log[2][LOG_BYTES];
static size_t s_log_len;
static int s_log_cur;
static unsigned s_log_dropped;
static portMUX_TYPE s_log_mux = portMUX_INITIALIZER_UNLOCKED;

static void log_line(const char *fmt, ...)
{
    char line[400];
    int n = snprintf(line, sizeof(line), "t=%lld ", (long long)esp_timer_get_time());
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2) {
        n = sizeof(line) - 2;
    }
    line[n++] = '\n';
    taskENTER_CRITICAL(&s_log_mux);
    if (s_log_len + n <= LOG_BYTES) {
        memcpy(s_log[s_log_cur] + s_log_len, line, n);
        s_log_len += n;
    } else {
        s_log_dropped++;
    }
    taskEXIT_CRITICAL(&s_log_mux);
}

// Take the lines collected so far, and start collecting into the other buffer.
static const char *log_take(size_t *len)
{
    taskENTER_CRITICAL(&s_log_mux);
    const char *buf = s_log[s_log_cur];
    *len = s_log_len;
    s_log_cur ^= 1;
    s_log_len = 0;
    taskEXIT_CRITICAL(&s_log_mux);
    return buf;
}

static void record(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    printf("%s\n", line);
    log_line("%s", line);
}

typedef struct stream_walk stream_walk_t;
static void stream_walk(int fd, stream_walk_t *w, httpd_req_t *list);

// The card's switch, FET1, on GPIO45 (low is on), driven by the LEDC so that its on-pulses are
// timed in hardware. Turning it on connects the card's empty 47 uF (C17) to the 3.3 V rail the P4
// runs from, which has about 85 uF and nothing in between to limit the current.
// The LEDC's output is inverted at the pad: its duty is the time the switch is on.
#define CARD_LEDC LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0

static void card_switch_off(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_12_BIT,
        .timer_num = LEDC_TIMER_0, .freq_hz = 19531, .clk_cfg = LEDC_USE_PLL_DIV_CLK,
    };  // 80 MHz / 4096: a pulse every 51.2 us, in steps of 12.5 ns
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ledc_channel_config_t ch = {
        .gpio_num = PIN_CARD_PWR, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0, .duty = 0, .flags.output_invert = 1,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch));
}

// On over a second: on-pulses from 12.5 ns, 12.5 ns longer every 10 ms, to 1.25 us. The rail
// recovers between them, and C17 is full before they are long. Then held on.
static void card_soft_on(void)
{
    for (uint32_t duty = 1; duty <= 100; duty++) {
        ESP_ERROR_CHECK(ledc_set_duty(CARD_LEDC, duty));
        ESP_ERROR_CHECK(ledc_update_duty(CARD_LEDC));
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_ERROR_CHECK(ledc_stop(CARD_LEDC, 1));
}

// A card left at 1.8 V by an earlier run fails identification, and only losing power resets it.
static void power_cycle_card(sd_pwr_ctrl_handle_t pwr)
{
    // VO4 to 3.3 V first, so GPIO45 high really turns the P-FET off; then the card off for
    // 1 s with its lines driven low.
    ESP_ERROR_CHECK(sd_pwr_ctrl_set_io_voltage(pwr, 3300));
    vTaskDelay(pdMS_TO_TICKS(10));
    static const gpio_num_t sd_pins[] = {GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_39,
                                         GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};
    const size_t n = sizeof(sd_pins) / sizeof(sd_pins[0]);
    card_switch_off();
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
        .max_files = 4,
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

#define RING_ALIGN 512u
#define PLANE_HEADER 128u                      // the plane header, one cache line before it
#define PLANE_OUT_MIN (PLANE_BYTES * 3u / 4u)  // contiguous room asked for before an encode
#define RUN_DIR MOUNT_POINT "/p4cap"

// What a frame is: taken when it ends, and carried with it to the card.
typedef struct {
    uint32_t sensor_frame;  // frames since the sensor started, from 1
    uint32_t pulse;         // the PPS edge it is centred on, counted from boot; NO_PULSE without one
    uint32_t second;        // the UTC second that was, or 0 while that isn't known
    uint32_t exposure_lines;  // as set when it ended; a change shows two frames later
    float err_us;           // its middle less that edge
    int64_t end_us;         // esp_timer at its end
    int64_t window_us;      // from its end until the next frame arrives over it in the frame buffer
} label_t;
#define NO_PULSE UINT32_MAX

// What the writer is sent: a plane, or one of these in frame.
#define REC_STOP (-1)
#define REC_LOG (-2)
#define REC_VOID (-3)  // frame num was overwritten part-way; the planes sent so far are not a frame
#define REC_LOST (-4)  // a frame that ended while another was being handled: never split

typedef struct {
    int frame;
    int plane;
    int num;     // REC_VOID: the frame's number
    label_t label;
    size_t off;  // the record's place in the ring: before a frame's first plane, a commit sector;
                 // then the plane's header and its JPEG
    size_t pre;  // the commit sector's bytes, or 0
    uint32_t len;  // the JPEG's length
    size_t end;  // where the ring's free space starts once this plane is written
    size_t span; // ring bytes this plane holds until then
} rec_t;

static uint32_t s_run_id;  // this run's, in every plane header and commit: another's is stale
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
static int s_fd = -1;  // the run's stream

// Writer statistics, per phase.
static int64_t s_write_us, s_worst_write_us;
static uint64_t s_bytes_written;
static int s_frames_written;
static const char *s_write_failure;
static volatile uint32_t s_slowest_ms;  // since the last status
static volatile size_t s_peak_since;    // of the ring, likewise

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
    size_t aligned = (r->pre + PLANE_HEADER + r->len + RING_ALIGN - 1) / RING_ALIGN * RING_ALIGN;
    r->end = r->off + aligned;
    taskENTER_CRITICAL(&s_ring_mux);
    // A plane placed at 0 after a wrap also holds the gap it skipped at the ring's end.
    r->span = aligned + (r->off < s_head ? s_ring_cap - s_head : 0);
    s_head = r->end;
    s_in_flight++;
    s_used += r->span;
    s_peak_used = s_used > s_peak_used ? s_used : s_peak_used;
    s_peak_since = s_used > s_peak_since ? s_used : s_peak_since;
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

static i2c_master_dev_handle_t s_cam;

// What the pod has been told, and what it is doing.
static volatile bool s_want;       // to record
static char s_stream_id[33];       // as
static volatile uint8_t s_state = CAMPOD_PODSTATUS_IDLE;
static const char *volatile s_unable = "still starting";  // why it can't record, or NULL
static bool s_card_mounted;
static volatile uint32_t s_free_mb;

// The time. A pulse is numbered by the lock task; GlobalTime says which second that was.
static portMUX_TYPE s_time_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_pulse_us;     // esp_timer at the last pulse
static uint32_t s_pulse;       // its number
static bool s_time_known;
static uint32_t s_second_of_0; // the UTC second pulse 0 was, or would have been

static esp_err_t write8(uint16_t reg, uint8_t val)
{
    uint8_t b[3] = {reg >> 8, reg & 0xff, val};
    return i2c_master_transmit(s_cam, b, sizeof(b), 100);
}

static esp_err_t write16(uint16_t reg, uint16_t val)
{
    uint8_t b[4] = {reg >> 8, reg & 0xff, val >> 8, val & 0xff};
    return i2c_master_transmit(s_cam, b, sizeof(b), 100);
}

static esp_err_t read_n(uint16_t reg, uint8_t *val, size_t n)
{
    uint8_t r[2] = {reg >> 8, reg & 0xff};
    return i2c_master_transmit_receive(s_cam, r, sizeof(r), val, n, 100);
}

// The regs partition: README.md, "The register partition".
typedef struct __attribute__((packed)) {
    char magic[8];
    uint32_t version, count, crc;
    char source[64];
} regs_header_t;

typedef struct __attribute__((packed)) {
    uint16_t addr;
    uint8_t value, op;
    uint16_t arg, zero;
} regs_record_t;

static bool write_reg_partition(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x41, "regs");
    regs_header_t h;
    if (!part || esp_partition_read(part, 0, &h, sizeof(h)) != ESP_OK ||
        memcmp(h.magic, "P4IMXREG", 8) != 0 || h.version != 1 ||
        sizeof(h) + h.count * sizeof(regs_record_t) > part->size) {
        record("RESULT test=\"registers\" failed=\"no register image in the regs partition\"");
        return false;
    }
    size_t n = h.count * sizeof(regs_record_t);
    regs_record_t *recs = malloc(n);
    if (!recs || esp_partition_read(part, sizeof(h), recs, n) != ESP_OK) {
        free(recs);
        record("RESULT test=\"registers\" failed=\"read\"");
        return false;
    }
    // zlib's CRC-32 is the ROM's little-endian CRC-32 with the usual pre- and post-inversion.
    uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)recs, n);
    if (crc != h.crc) {
        free(recs);
        record("RESULT test=\"registers\" failed=\"crc 0x%08lx, header says 0x%08lx\"",
               (unsigned long)crc, (unsigned long)h.crc);
        return false;
    }
    unsigned written = 0, skipped = 0;
    esp_err_t err = ESP_OK;
    for (uint32_t i = 0; i < h.count && err == ESP_OK; i++) {
        const regs_record_t *r = &recs[i];
        if (r->op == 0) {
            err = write8(r->addr, r->value);
            written++;
        } else if (r->op == 1) {
            uint8_t v = 0;
            err = read_n(r->addr, &v, 1);
            if (err == ESP_OK && v != r->value) {
                i += r->arg;
                skipped += r->arg;
            }
        } else {
            err = ESP_ERR_INVALID_ARG;
        }
    }
    free(recs);
    record("RESULT test=\"registers\" source=\"%.64s\" records=%lu written=%u skipped=%u err=%s",
           h.source, (unsigned long)h.count, written, skipped, esp_err_to_name(err));
    return err == ESP_OK;
}


// Software reset (the module's power and reset are not wired to the P4), the register
// partition, then the controls: one frame a second, the driver's default exposure and gains.
static bool sensor_setup(void)
{
    if (write8(REG_SW_RESET, 1) != ESP_OK) {
        record("RESULT test=\"sensor\" failed=\"software reset\"");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    if (write8(REG_MODE_SELECT, 0) != ESP_OK || !write_reg_partition()) {
        return false;
    }
    return write16(REG_FRAME_LENGTH, FRAME_LINES_1S) == ESP_OK &&
           write16(REG_EXPOSURE, EXPOSURE_LINES) == ESP_OK &&
           write16(REG_ANALOG_GAIN, ANALOG_GAIN) == ESP_OK &&
           write16(REG_DIGITAL_GAIN, DIGITAL_GAIN) == ESP_OK &&
           write8(REG_ORIENTATION, 0) == ESP_OK &&
           write16(REG_TEST_PATTERN, 0) == ESP_OK;
}

// The frame buffer: the CSI DMA writes every frame into it. on_trans_finished stamps the
// frame's end and wakes the capture loop.
static uint8_t *s_raw;
static QueueHandle_t s_label_q;  // each frame that has ended, from the lock task
static volatile int64_t s_frame_end_us;
static label_t s_last_label;  // for the status, which can bear a torn read
static volatile int s_last_lines;

// The PPS lock. The MCPWM capture timer stamps both sides: the PPS edge latches it in hardware,
// and a frame's end latches it from the CSI DMA's interrupt, whose first act is
// on_get_new_trans. A task of its own runs the loop, so the frame length is written on time
// whatever the split and the card are doing.
#define PPS_GPIO GPIO_NUM_21
#define PPS_TOLERANCE_US 200.0
#define PPS_SETTLE_FRAMES 10  // after first being inside the tolerance, before counting
enum { CH_PPS, CH_FRAME, CH_COUNT };  // capture channels, in the order they are made

typedef struct {
    int ch;
    uint32_t count;
    int64_t at_us;
} stamp_t;

static QueueHandle_t s_stamp_q;
static volatile bool s_streaming;
static volatile unsigned s_stamps_lost;
static struct {
    int frames, locked_at, counted, outside, jumps, odd_pulses, write_errors;
    double sum, sum2, worst;
} s_lock;

static bool IRAM_ATTR on_stamp(mcpwm_cap_channel_handle_t h, const mcpwm_capture_event_data_t *e, void *u)
{
    stamp_t s = {.ch = (int)(intptr_t)u, .count = e->cap_value,
                 .at_us = esp_timer_get_time()};
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(s_stamp_q, &s, &woken) != pdTRUE) {
        s_stamps_lost++;
    }
    return woken == pdTRUE;
}

static void lock_task(void *arg)
{
    uint32_t hz = (uint32_t)(uintptr_t)arg;
    // The shortest frame leaves the split its time: 0.72 s, less the readout, is 652 ms. The
    // longest is the 16-bit register's, less what libcamera leaves (0xffdc).
    const pps_lock_config_t cfg = {.hz = hz, .line_s = 15648 / 595.2e6, .base_lines = FRAME_LINES_1S,
                                   .min_lines = 27400, .max_lines = 65500,
                                   .mid_lines = (HEIGHT + EXPOSURE_LINES) / 2.0};
    int32_t exposure = EXPOSURE_LINES, mark = 0;
    pps_lock_t lock;
    pps_lock_init(&lock, &cfg);
    int written[PPS_LOCK_DELAY] = {FRAME_LINES_1S, FRAME_LINES_1S, FRAME_LINES_1S};  // by frame number
    for (;;) {
        stamp_t s;
        xQueueReceive(s_stamp_q, &s, portMAX_DELAY);
        if (s.ch == CH_PPS) {
            double dt = pps_lock_pulse(&lock, s.count);
            taskENTER_CRITICAL(&s_time_mux);
            s_pulse_us = s.at_us;
            s_pulse = lock.pulse;
            taskEXIT_CRITICAL(&s_time_mux);
            if (dt != 0 && (dt < 0.999 || dt > 1.001)) {
                s_lock.odd_pulses++;
                log_line("pps interval_s=%.6f", dt);
            }
            continue;
        }
        lock.c.offset_s = s_set_offset_us / 1e6;
        if (s_set_exposure != exposure) {
            exposure = s_set_exposure;
            lock.c.mid_lines = (HEIGHT + exposure) / 2.0;
            s_lock.write_errors += write16(REG_EXPOSURE, (uint16_t)exposure) != ESP_OK;
        }
        pps_lock_out_t o;
        pps_lock_frame(&lock, s.count, &o);
        esp_err_t err = write16(REG_FRAME_LENGTH, o.lines);
        s_lock.write_errors += err != ESP_OK;
        int n = ++s_lock.frames;
        if (s_set_mark != mark) {
            mark = s_set_mark;
            s_lock.write_errors += write16(REG_TEST_PATTERN, mark ? 1 : 0) != ESP_OK;  // 1: solid colour
        }
        for (uint16_t reg = REG_TEST_PATTERN + 2; mark && reg <= REG_TEST_PATTERN + 8; reg += 2) {
            s_lock.write_errors += write16(reg, (uint16_t)(200 + 40 * (n % 16))) != ESP_OK;
        }
        written[n % PPS_LOCK_DELAY] = o.lines;
        // The period that has just begun was set PPS_LOCK_DELAY - 1 frames ago.
        int lines = written[(n + 1) % PPS_LOCK_DELAY];
        label_t label = {.sensor_frame = n, .pulse = o.valid ? o.pulse : NO_PULSE,
                         .err_us = o.valid ? (float)((o.err_s + lock.c.offset_s) * 1e6) : 0, .end_us = s_frame_end_us,
                         .window_us = (int64_t)(lines - (int)HEIGHT) * LINE_NS / 1000 - 1000};
        label.exposure_lines = (uint32_t)exposure;
        taskENTER_CRITICAL(&s_time_mux);
        label.second = o.valid && s_time_known ? s_second_of_0 + o.pulse : 0;
        taskEXIT_CRITICAL(&s_time_mux);
        s_last_label = label;
        s_last_lines = o.lines;
        xQueueSend(s_label_q, &label, 0);
        if (!o.valid) {
            continue;
        }
        double us = o.err_s * 1e6;
        s_lock.jumps += o.jump;
        if (!s_lock.locked_at && us > -PPS_TOLERANCE_US && us < PPS_TOLERANCE_US) {
            s_lock.locked_at = n;
        }
        if (s_lock.locked_at && n >= s_lock.locked_at + PPS_SETTLE_FRAMES) {
            double a = us < 0 ? -us : us;
            s_lock.counted++;
            s_lock.outside += a > PPS_TOLERANCE_US;
            s_lock.sum += us;
            s_lock.sum2 += us * us;
            s_lock.worst = a > s_lock.worst ? a : s_lock.worst;
        }
        if (s_state == CAMPOD_PODSTATUS_RECORDING) {
            log_line("lock sensor_frame=%d pulse=%lu second=%lu err_us=%.2f lines=%d integral=%.3f jump=%d i2c=%s",
                     n, (unsigned long)o.pulse, (unsigned long)label.second, us, o.lines, lock.integral,
                     o.jump, esp_err_to_name(err));
        }
    }
}

static void lock_start(void)
{
    s_stamp_q = xQueueCreate(32, sizeof(stamp_t));
    mcpwm_cap_timer_handle_t timer = NULL;
    mcpwm_capture_timer_config_t tcfg = {.group_id = 0, .clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT};
    ESP_ERROR_CHECK(mcpwm_new_capture_timer(&tcfg, &timer));
    for (int i = 0; i < CH_COUNT; i++) {
        mcpwm_capture_channel_config_t ccfg = {.gpio_num = i == CH_PPS ? PPS_GPIO : -1,
                                               .prescale = 1, .flags.neg_edge = i == CH_PPS};
        mcpwm_cap_channel_handle_t ch = NULL;
        ESP_ERROR_CHECK(mcpwm_new_capture_channel(timer, &ccfg, &ch));
        mcpwm_capture_event_callbacks_t cbs = {.on_cap = on_stamp};
        ESP_ERROR_CHECK(mcpwm_capture_channel_register_event_callbacks(ch, &cbs, (void *)(intptr_t)i));
        ESP_ERROR_CHECK(mcpwm_capture_channel_enable(ch));
    }
    ESP_ERROR_CHECK(gpio_pulldown_en(PPS_GPIO));
    ESP_ERROR_CHECK(mcpwm_capture_timer_enable(timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_start(timer));
    uint32_t hz = 0;
    ESP_ERROR_CHECK(mcpwm_capture_timer_get_resolution(timer, &hz));
    xTaskCreatePinnedToCore(lock_task, "pps_lock", 6144, (void *)(uintptr_t)hz, 10, NULL, 1);
}

static bool on_get_new_trans(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *u)
{
    if (s_streaming) {  // esp_cam_ctlr_start calls this once too
        s_frame_end_us = esp_timer_get_time();
        mcpwm_ll_trigger_soft_capture(MCPWM_LL_GET_HW(0), CH_FRAME);
    }
    t->buffer = s_raw;
    t->buflen = FRAME_BYTES;
    return false;
}

static bool on_trans_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *u)
{
    return false;  // the lock task labels the frame and passes it on
}

static esp_cam_ctlr_handle_t camera_start(void)
{
    esp_ldo_channel_config_t ldo_cfg = {.chan_id = MIPI_PHY_LDO_CHAN, .voltage_mv = MIPI_PHY_LDO_MV};
    esp_ldo_channel_handle_t ldo = NULL;
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo_cfg, &ldo));
    esp_cam_ctlr_csi_config_t csi_cfg = {
        .ctlr_id = 0,
        .h_res = WIDTH,
        .v_res = HEIGHT,
        .data_lane_num = 2,
        .lane_bit_rate_mbps = LANE_MBPS,
        .input_data_color_type = CAM_CTLR_COLOR_RAW10,
        .output_data_color_type = CAM_CTLR_COLOR_RAW10,
        .data_type = {.bits_per_pixel = 10, .data_type_min = CSI_DT_RAW10,
                      .data_type_max = CSI_DT_RAW10},
        .queue_items = 1,
        .bk_buffer_dis = 1,
    };
    esp_cam_ctlr_handle_t cam = NULL;
    if (esp_cam_new_csi_ctlr(&csi_cfg, &cam) != ESP_OK) {
        record("RESULT test=\"camera\" failed=\"csi controller\"");
        return NULL;
    }
    // The ISP has to exist, bypassed, with its line size in 32-bit words:
    // ../p4-imx708-bench/README.md.
    esp_isp_processor_cfg_t isp_cfg = {
        .clk_hz = 80 * 1000 * 1000,
        .input_data_source = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type = ISP_COLOR_RAW10,
        .output_data_color_type = ISP_COLOR_RAW10,
        .h_res = 1920,
        .v_res = HEIGHT,
        .flags.bypass_isp = 1,
    };
    isp_proc_handle_t isp = NULL;
    if (esp_isp_new_processor(&isp_cfg, &isp) != ESP_OK) {
        record("RESULT test=\"camera\" failed=\"isp\"");
        return NULL;
    }
    ISP.frame_cfg.hadr_num = WIDTH * 10u / 32u - 1u;
    esp_cam_ctlr_evt_cbs_t cbs = {.on_get_new_trans = on_get_new_trans,
                                  .on_trans_finished = on_trans_finished};
    ESP_ERROR_CHECK(esp_cam_ctlr_register_event_callbacks(cam, &cbs, NULL));
    ESP_ERROR_CHECK(esp_cam_ctlr_enable(cam));
    return cam;
}

// Split one Bayer plane out of the RAW10 frame at 8 bits: plane 0 R (even rows, even
// columns), 1 Gr, 2 Gb, 3 B. A RAW10 group is four pixels' high bytes then their low two
// bits; the plane's pixels in a group are bytes col and col + 2, taken as they are (the
// pixel's top 8 bits).
//
// The CPU only picks bytes: the AXI GDMA moves CHUNK_ROWS raw rows at a time from PSRAM into
// one of two internal-SRAM buffers while the CPU works on the other, and moves the plane rows
// out the same way. Copied by the CPU through the cache, PSRAM ran at about 100 MB/s: a frame's
// split took 297 ms copying rows in, 121 ms picking bytes, 118 ms copying rows out.
#define CHUNK_ROWS 16u                                // raw rows a chunk, both parities
#define CHUNK_IN_BYTES (CHUNK_ROWS * LINE_BYTES)      // 92,160
#define CHUNK_OUT_BYTES (CHUNK_ROWS / 2u * PLANE_W)   // 18,432
static uint8_t *s_in[2], *s_out[2];
static SemaphoreHandle_t s_in_done[2], s_out_done[2];
static async_memcpy_handle_t s_mcp;
static unsigned s_check_bad;
static int64_t s_split_wait_in_us, s_split_ext_us, s_split_wait_out_us;

static bool mcp_done(async_memcpy_handle_t h, async_memcpy_event_t *e, void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)arg, &woken);
    return woken == pdTRUE;
}

static bool split_init(void)
{
    async_memcpy_config_t cfg = ASYNC_MEMCPY_DEFAULT_CONFIG();
    cfg.backlog = 4;
    cfg.dma_burst_size = 64;
    if (esp_async_memcpy_install_gdma_axi(&cfg, &s_mcp) != ESP_OK) {
        return false;
    }
    for (int i = 0; i < 2; i++) {
        s_in[i] = heap_caps_aligned_alloc(128, CHUNK_IN_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        s_out[i] = heap_caps_aligned_alloc(128, CHUNK_OUT_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        s_in_done[i] = xSemaphoreCreateBinary();
        s_out_done[i] = xSemaphoreCreateBinary();
        if (!s_in[i] || !s_out[i]) {
            return false;
        }
    }
    return true;
}

// Pick the plane's bytes out of one RAW10 row, four groups (20 bytes, five words) at a time:
// the plane's pixels are bytes col and col + 2 of each 5-byte group, so for col 0 bytes
// 0 2 5 7 10 12 15 17 and for col 1 bytes 1 3 6 8 11 13 16 18 of the 20.
#define BYTE_OF(k) ((w[(k) / 4] >> (((k) % 4) * 8)) & 0xffu)
static inline void extract_row(const uint8_t *row, uint8_t *out, unsigned col)
{
    const uint32_t *w = (const uint32_t *)row;
    uint32_t *o = (uint32_t *)out;
    if (col == 0) {
        for (unsigned x = 0; x < PLANE_W / 8; x++, w += 5, o += 2) {
            o[0] = BYTE_OF(0) | BYTE_OF(2) << 8 | BYTE_OF(5) << 16 | BYTE_OF(7) << 24;
            o[1] = BYTE_OF(10) | BYTE_OF(12) << 8 | BYTE_OF(15) << 16 | BYTE_OF(17) << 24;
        }
    } else {
        for (unsigned x = 0; x < PLANE_W / 8; x++, w += 5, o += 2) {
            o[0] = BYTE_OF(1) | BYTE_OF(3) << 8 | BYTE_OF(6) << 16 | BYTE_OF(8) << 24;
            o[1] = BYTE_OF(11) | BYTE_OF(13) << 8 | BYTE_OF(16) << 16 | BYTE_OF(18) << 24;
        }
    }
}


static void split_raw10_plane(const uint8_t *raw, uint8_t *plane, unsigned p)
{
    const unsigned parity = p >> 1, col = p & 1, nchunks = HEIGHT / CHUNK_ROWS;
    bool out_pending[2] = {false, false};
    ESP_ERROR_CHECK(esp_async_memcpy(s_mcp, s_in[0], (void *)raw, CHUNK_IN_BYTES, mcp_done,
                                     s_in_done[0]));
    for (unsigned c = 0; c < nchunks; c++) {
        const unsigned b = c & 1;
        int64_t t0 = esp_timer_get_time();
        xSemaphoreTake(s_in_done[b], portMAX_DELAY);
        if (c + 1 < nchunks) {
            ESP_ERROR_CHECK(esp_async_memcpy(s_mcp, s_in[b ^ 1],
                                             (void *)(raw + (size_t)(c + 1) * CHUNK_IN_BYTES),
                                             CHUNK_IN_BYTES, mcp_done, s_in_done[b ^ 1]));
        }
        if (out_pending[b]) {
            xSemaphoreTake(s_out_done[b], portMAX_DELAY);
        }
        int64_t t1 = esp_timer_get_time();
        for (unsigned r = 0; r < CHUNK_ROWS / 2; r++) {
            extract_row(s_in[b] + (2u * r + parity) * LINE_BYTES, s_out[b] + r * PLANE_W, col);
        }
        int64_t t2 = esp_timer_get_time();
        ESP_ERROR_CHECK(esp_async_memcpy(s_mcp, plane + (size_t)c * CHUNK_OUT_BYTES, s_out[b],
                                         CHUNK_OUT_BYTES, mcp_done, s_out_done[b]));
        out_pending[b] = true;
        s_split_wait_in_us += t1 - t0;
        s_split_ext_us += t2 - t1;
    }
    int64_t t3 = esp_timer_get_time();
    for (int b = 0; b < 2; b++) {
        if (out_pending[b]) {
            xSemaphoreTake(s_out_done[b], portMAX_DELAY);
        }
    }
    s_split_wait_out_us += esp_timer_get_time() - t3;
}

// A check on the split, for the first frame: every 97th plane pixel against the RAW10 frame.
static unsigned check_plane(const uint8_t *raw, const uint8_t *plane, unsigned p)
{
    unsigned bad = 0;
    for (size_t i = 0; i < PLANE_BYTES; i += 97) {
        size_t y = i / PLANE_W, x = i % PLANE_W;
        size_t px = 2 * x + (p & 1);  // pixel column in the raw row
        uint8_t want = raw[(2 * y + (p >> 1)) * LINE_BYTES + px / 4 * 5 + px % 4];
        bad += plane[i] != want;
    }
    return bad;
}

static double gain_of(unsigned code) { return 1024.0 / (1024.0 - code); }

static unsigned code_of(double gain)
{
    double c = 1024.0 - 1024.0 / gain;
    return c < GAIN_CODE_MIN ? GAIN_CODE_MIN : c > GAIN_CODE_MAX ? GAIN_CODE_MAX : (unsigned)c;
}

// The median of a sample of the frame's Gr pixels (every 97th), in 10-bit units from the high
// byte. Read from the frame buffer before the next frame starts arriving into it.
static unsigned green_median(const uint8_t *f)
{
    static uint16_t hist[256];
    memset(hist, 0, sizeof(hist));
    unsigned n = 0;
    for (size_t i = 0; i < (size_t)PLANE_W * PLANE_H; i += 97, n++) {
        size_t y = i / PLANE_W * 2, px = i % PLANE_W * 2 + 1;
        hist[f[y * LINE_BYTES + px / 4 * 5 + px % 4]]++;
    }
    unsigned acc = 0;
    for (unsigned v = 0; v < 256; v++) {
        acc += hist[v];
        if (acc * 2 >= n) {
            return v * 4;
        }
    }
    return 1020;
}

// A log record: a 128-byte header ("P4LG", sequence number, text length, zero-filled), the
// text, and zeros to the next 512-byte boundary, so every write stays sector-aligned.
static uint8_t s_log_rec[PLANE_HEADER + LOG_BYTES + RING_ALIGN] __attribute__((aligned(128)));
static uint32_t s_log_seq;

static size_t s_part_pos;  // bytes written to the current file

static void write_log_record(void)
{
    size_t len;
    const char *text = log_take(&len);
    if (len == 0 || s_fd < 0) {
        return;
    }
    uint32_t *h = (uint32_t *)s_log_rec;
    memset(s_log_rec, 0, PLANE_HEADER);
    memcpy(h, "P4LG", 4);
    h[1] = s_log_seq++;
    h[2] = (uint32_t)len;
    h[3] = s_run_id;
    memcpy(s_log_rec + PLANE_HEADER, text, len);
    size_t n = (PLANE_HEADER + len + RING_ALIGN - 1) / RING_ALIGN * RING_ALIGN;
    memset(s_log_rec + PLANE_HEADER + len, 0, n - PLANE_HEADER - len);
    if (!s_write_failure && write(s_fd, s_log_rec, n) != (ssize_t)n) {
        s_write_failure = "write";
    }
    s_part_pos += n;
}

static void log_flush(void)
{
    rec_t r = {.frame = REC_LOG};
    xQueueSend(s_rec_q, &r, portMAX_DELAY);
}

// The commit. Planes go to the card as they are encoded, and are a frame only once a commit says so.
// A frame's commit goes out in front of the next frame's first plane, in the same write, so the card has
// taken the whole frame by then and no write is added; the last one goes with the end record. A
// frame lost or overwritten gets an entry too, saying which it was and why.
#define COMMIT_BYTES RING_ALIGN
enum { COMMIT_GOOD = 1, COMMIT_OVERWRITTEN, COMMIT_NEVER_SPLIT, COMMIT_NOT_WRITTEN, COMMIT_REASONS };
typedef struct {
    uint32_t status, frame, sensor_frame, pulse;
    float err_us;
    uint32_t len[4], exposure_lines;
    int64_t end_us;
    uint32_t second, zero[3];  // the UTC second of the pulse, or 0
} commit_t;
#define COMMITS_PER_SECTOR 7
typedef struct {
    char magic[4];  // "P4CM"
    uint32_t run_id, count, crc;  // the CRC-32 of the entries
    uint32_t zero[12];
    commit_t entry[COMMITS_PER_SECTOR];
} commit_sector_t;
_Static_assert(sizeof(commit_t) == 64 && sizeof(commit_sector_t) == COMMIT_BYTES, "commit layout");

static commit_t s_pending[64];
static int s_npending;
static int s_commits[COMMIT_REASONS];
static int s_files;  // of this recording
static unsigned s_gain_code = ANALOG_GAIN;

static void commit(uint32_t status, uint32_t frame, const label_t *l, const uint32_t *len)
{
    commit_t c = {.status = status, .frame = frame, .sensor_frame = l->sensor_frame, .pulse = l->pulse,
                  .err_us = l->err_us, .exposure_lines = l->exposure_lines, .end_us = l->end_us,
                  .second = l->second};
    if (len) {
        memcpy(c.len, len, sizeof(c.len));
    }
    s_commits[status]++;
    if (s_npending < (int)(sizeof(s_pending) / sizeof(s_pending[0]))) {
        s_pending[s_npending++] = c;
    } else {
        s_write_failure = "commits";
    }
}

static void take_commits(commit_sector_t *sector)
{
    int n = s_npending < COMMITS_PER_SECTOR ? s_npending : COMMITS_PER_SECTOR;
    memset(sector, 0, sizeof(*sector));
    memcpy(sector->magic, "P4CM", 4);
    sector->run_id = s_run_id;
    sector->count = n;
    memcpy(sector->entry, s_pending, n * sizeof(commit_t));
    sector->crc = esp_rom_crc32_le(0, (const uint8_t *)sector->entry, sizeof(sector->entry));
    s_npending -= n;
    memmove(s_pending, s_pending + n, s_npending * sizeof(commit_t));
}

#define STREAM_HEADER 128u
#define STREAM_SECTOR 512u

struct stream_walk {
    const char *want;  // NULL: just find the end
    int frame, plane;  // the plane to find, if want
    off_t found_off;   // its JPEG's offset, or -1
    uint32_t found_len;
    off_t end;         // bytes up to and including the end record (or the last plane)
    size_t log_bytes;  // log text in the stream
    int planes, log_records;
    int commits[COMMIT_REASONS];  // entries by status
    bool ended;                   // it has its end record
    commit_t last;                // the last entry
    uint32_t run_id;              // the run it belongs to; 0 takes the file's first
    httpd_req_t *log;  // if set, the log text is sent here as it is found
};

// A recording's files: <stream id>.p4s, then <stream id>-1.p4s and on; a start with an id already on the
// card goes on from the next free one. Each is reserved whole beforehand, as next.p4s, and renamed when it
// is wanted. That is done in the background by a task below the writer: while the pod is idle, and in a
// recording once the card has stalled and the writer has caught up, so as not to meet the next stall, or
// from halfway through the file if it hasn't stalled by then (../p4-bench/experiments.md, topic 3).
// FatFs locks the volume for the length of a call, so it goes in steps and the writer gets in between.
#define RESERVE_STEP (16u * 1024u * 1024u)
static int s_part, s_part_frames;
static volatile bool s_next_ok;  // next.p4s is there and whole
#define NEXT_PATH RUN_DIR "/next.p4s"
static volatile bool s_reserving;
static SemaphoreHandle_t s_reserve_go, s_reserve_done;
#define STALL_US 1000000
static bool s_reserve_due, s_stalled;  // the writer's: the next file isn't reserved; a stall since

// The writer, after each frame.
static void reserve_when_quiet(int frame, int64_t write_us)
{
    s_stalled = s_stalled || write_us > STALL_US;
    bool half = s_part_pos > PART_BYTES / 2;
    if (s_reserve_due && ((s_stalled && s_used == 0) || half)) {
        s_reserve_due = false;
        log_line("reserve start frame=%d stalled=%d ring_mb=%.2f", frame, s_stalled, s_used / 1e6);
        xSemaphoreGive(s_reserve_go);
    }
}

static struct {
    int n, over_1s;
    int64_t sum, worst;
} s_wstat[2];  // frame writes, by whether a reservation was running at the frame's end

static void write_stats(int64_t us, bool reserving)
{
    s_wstat[reserving].n++;
    s_wstat[reserving].sum += us;
    s_wstat[reserving].over_1s += us > 1000000;
    s_wstat[reserving].worst = us > s_wstat[reserving].worst ? us : s_wstat[reserving].worst;
}

#define PATH_BYTES 64
static void part_path(int part, char *path)
{
    if (part == 0) {
        snprintf(path, PATH_BYTES, RUN_DIR "/%s.p4s", s_stream_id);
    } else {
        snprintf(path, PATH_BYTES, RUN_DIR "/%s-%d.p4s", s_stream_id, part);
    }
}

static void reserve_next(void)
{
    int64_t t0 = esp_timer_get_time(), worst = 0;
    int fd = open(NEXT_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    bool ok = fd >= 0;
    for (off_t at = 0; ok && at < (off_t)PART_BYTES;) {
        int64_t t = esp_timer_get_time();
        at = at + RESERVE_STEP < PART_BYTES ? at + RESERVE_STEP : PART_BYTES;
        ok = lseek(fd, at, SEEK_SET) == at;
        t = esp_timer_get_time() - t;
        worst = t > worst ? t : worst;
    }
    if (fd >= 0) {
        ok = fsync(fd) == 0 && ok;
        close(fd);
    }
    uint64_t total = 0, left = 0;
    if (esp_vfs_fat_info(MOUNT_POINT, &total, &left) == ESP_OK) {
        s_free_mb = (uint32_t)(left / 1000000);
    }
    s_next_ok = ok;
    record("RESULT test=\"reserve\" ok=%d bytes=%u ms=%.0f worst_step_ms=%.1f free_mb=%lu", ok, PART_BYTES,
           (esp_timer_get_time() - t0) / 1000.0, worst / 1000.0, (unsigned long)s_free_mb);
}

static void reserve_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_reserve_go, portMAX_DELAY);
        s_reserving = true;
        reserve_next();
        s_reserving = false;
        xSemaphoreGive(s_reserve_done);
    }
}

// Make the reserved file this recording's part s_part, and open it.
static bool take_next(void)
{
    char path[PATH_BYTES];
    part_path(s_part, path);
    s_fd = s_next_ok && rename(NEXT_PATH, path) == 0 ? open(path, O_WRONLY) : -1;
    s_next_ok = false;
    s_reserve_due = true;
    s_stalled = false;
    s_part_pos = 0;
    s_part_frames = 0;
    s_files++;
    return s_fd >= 0;
}

static void end_part(void)
{
    // What is left to commit, then the end record, in one write.
    static uint8_t tail[(sizeof(s_pending) / sizeof(s_pending[0]) / COMMITS_PER_SECTOR + 2) * COMMIT_BYTES]
        __attribute__((aligned(128)));
    size_t n = 0;
    while (s_npending > 0) {
        take_commits((commit_sector_t *)(tail + n));
        n += COMMIT_BYTES;
    }
    uint32_t *end_rec = (uint32_t *)(tail + n);
    memset(end_rec, 0, COMMIT_BYTES);
    memcpy(end_rec, "P4EN", 4);
    end_rec[1] = (uint32_t)s_part_frames;
    n += COMMIT_BYTES;
    if (write(s_fd, tail, n) != (ssize_t)n) {
        s_write_failure = "write";
    }
    fsync(s_fd);
    close(s_fd);
    s_fd = -1;
}

// Called by the writer before a frame that may not fit.
static void next_part(int frame)
{
    int64_t t0 = esp_timer_get_time();
    end_part();
    int64_t t1 = esp_timer_get_time();
    xSemaphoreTake(s_reserve_done, portMAX_DELAY);
    int64_t t2 = esp_timer_get_time();
    s_part++;
    if (!take_next()) {
        s_write_failure = "next file";
    }
    record("RESULT test=\"rollover\" to_part=%d at_frame=%d close_ms=%.1f wait_reserved_ms=%.1f "
           "open_ms=%.1f ring_mb=%.2f", s_part, frame, (t1 - t0) / 1000.0, (t2 - t1) / 1000.0,
           (esp_timer_get_time() - t2) / 1000.0, s_used / 1e6);
}

static void writer_task(void *arg)
{
    (void)arg;
    int64_t frame_us = 0;
    uint32_t len[4] = {0};
    for (;;) {
        rec_t r;
        xQueueReceive(s_rec_q, &r, portMAX_DELAY);
        if (r.frame == REC_LOG) {
            write_log_record();
            continue;
        }
        if (r.frame == REC_LOST) {
            commit(COMMIT_NEVER_SPLIT, UINT32_MAX, &r.label, NULL);
            continue;
        }
        if (r.frame == REC_VOID) {
            commit(COMMIT_OVERWRITTEN, r.num, &r.label, NULL);
            frame_us = 0;
            if (r.plane > 0) {
                taskENTER_CRITICAL(&s_ring_mux);
                s_frames_held--;
                taskEXIT_CRITICAL(&s_ring_mux);
            }
            continue;
        }
        if (r.frame == REC_STOP) {
            if (s_fd >= 0) {
                end_part();
            }
            frame_us = 0;
            xSemaphoreGive(s_writer_done);
            continue;
        }
        if (r.plane == 0 && s_part_pos > PART_BYTES - PART_SPARE) {
            next_part(r.frame);
        }
        int64_t t0 = esp_timer_get_time();
        size_t n = r.pre + (PLANE_HEADER + r.len + RING_ALIGN - 1) / RING_ALIGN * RING_ALIGN;
        if (r.pre) {
            take_commits((commit_sector_t *)(s_ring + r.off));
            esp_cache_msync(s_ring + r.off, r.pre, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        }
        len[r.plane] = r.len;
        if (!s_write_failure && (s_fd < 0 || write(s_fd, s_ring + r.off, n) != (ssize_t)n)) {
            s_write_failure = "write";
        }
        s_part_pos += n;
        s_bytes_written += r.len;
        frame_us += esp_timer_get_time() - t0;
        ring_free(&r);
        if (r.plane == 3) {
            commit(s_write_failure ? COMMIT_NOT_WRITTEN : COMMIT_GOOD, r.frame, &r.label, len);
            log_line("written frame=%d write_ms=%.1f ring_mb=%.2f reserving=%d", r.frame,
                     frame_us / 1000.0, s_used / 1e6, s_reserving);
            uint32_t ms = (uint32_t)(frame_us / 1000);
            s_slowest_ms = ms > s_slowest_ms ? ms : s_slowest_ms;
            s_write_us += frame_us;
            s_worst_write_us = frame_us > s_worst_write_us ? frame_us : s_worst_write_us;
            s_frames_written++;
            s_part_frames++;
            write_stats(frame_us, s_reserving);
            reserve_when_quiet(r.frame, frame_us);
            frame_us = 0;
        }
    }
}

// An HTTP server on the board's Ethernet port, so a recording can be pulled at the bench without taking
// the card out. While the pod is recording it answers 503. DELETE a recording's file once it is
// safe elsewhere. GET a directory under the card for a
// listing (one "name size" line each, directories marked with a trailing /), GET a file for
// its bytes: curl http://<address>/p4cap/run.p4s. The address comes from DHCP and is printed.
//
// Ethernet as Olimex's own example sets it up for this board: the P4's EMAC with IDF's default
// P4 pins (MDC 31, MDIO 52, RMII reference clock in on GPIO50), the IP101GRR PHY at address 1
// with its reset on GPIO51, driven by IDF's generic IEEE 802.3 PHY driver.
//
// The DHCP request carries a hostname (option 12), campod-p4- and the last three bytes of
// the board's Ethernet MAC, so the network's DHCP server can put it in DNS and each board's
// name is its own.
#define ETH_PHY_ADDR 1
#define ETH_PHY_RST_GPIO 51
#define SERVE_CHUNK (32 * 1024)

// A stream (../p4-jpeg-bench/README.md, "The stream format") is walked record by record: a
// plane record's 128-byte header gives its JPEG's length, so the next record starts at the
// next 512-byte boundary after it. The walk ends at the end record, or at the first record that
// is not the next plane in order (a run cut short: what follows is preallocated space that may
// hold an earlier run's records), the same rule as split_stream.py.
static const char *STREAM_PLANES[4] = {"R", "Gr", "Gb", "B"};

static void stream_walk(int fd, stream_walk_t *w, httpd_req_t *list)
{
    off_t pos = 0;
    int next_frame = -1, next_plane = 0;  // a file starts at its own first frame and log record
    int64_t next_log = -1;
    uint32_t h[8];
    static char line[64];
    uint32_t run_id = w->run_id;
    bool found_good = false;
    w->found_off = -1;
    for (;;) {
        if (lseek(fd, pos, SEEK_SET) != pos || read(fd, h, sizeof(h)) != (ssize_t)sizeof(h)) {
            break;
        }
        if (memcmp(h, "P4EN", 4) == 0) {
            pos += STREAM_SECTOR;
            w->ended = true;
            break;
        }
        if (memcmp(h, "P4CM", 4) == 0) {
            static commit_sector_t c;
            lseek(fd, pos, SEEK_SET);
            run_id = run_id ? run_id : h[1];
            if (h[1] != run_id || read(fd, &c, sizeof(c)) != (ssize_t)sizeof(c) ||
                c.count > COMMITS_PER_SECTOR ||
                c.crc != esp_rom_crc32_le(0, (const uint8_t *)c.entry, sizeof(c.entry))) {
                break;
            }
            for (uint32_t i = 0; i < c.count; i++) {
                const commit_t *e = &c.entry[i];
                w->commits[e->status < COMMIT_REASONS ? e->status : 0]++;
                w->last = *e;
                found_good = found_good || (e->status == COMMIT_GOOD && (int)e->frame == w->frame);
                for (int p = 0; list && e->status == COMMIT_GOOD && p < 4; p++) {
                    int n = snprintf(line, sizeof(line), "%03lu_%s.jpg %lu\n", (unsigned long)e->frame,
                                     STREAM_PLANES[p], (unsigned long)e->len[p]);
                    httpd_resp_send_chunk(list, line, n);
                }
            }
            pos += STREAM_SECTOR;
            continue;
        }
        if (memcmp(h, "P4LG", 4) == 0) {
            // A log record: header, then h[2] bytes of text. Out of sequence means stale.
            next_log = next_log < 0 ? h[1] : next_log;
            run_id = run_id ? run_id : h[3];
            if (h[1] != next_log || h[3] != run_id) {
                break;
            }
            if (w->log) {
                static char text[2048];
                off_t left = h[2];
                lseek(fd, pos + STREAM_HEADER, SEEK_SET);
                while (left > 0) {
                    ssize_t n = read(fd, text, left < (off_t)sizeof(text) ? (size_t)left : sizeof(text));
                    if (n <= 0) {
                        break;
                    }
                    httpd_resp_send_chunk(w->log, text, n);
                    left -= n;
                }
            }
            w->log_bytes += h[2];
            w->log_records++;
            next_log++;
            pos += (STREAM_HEADER + h[2] + STREAM_SECTOR - 1) / STREAM_SECTOR * STREAM_SECTOR;
            continue;
        }
        // The next plane of this frame, or the first of a later one: a frame given up part-way leaves
        // fewer than four.
        if (memcmp(h, "P4PL", 4) != 0 || h[4] != run_id ||
            (!((int)h[1] == next_frame && (int)h[2] == next_plane) &&
             !(h[2] == 0 && (int)h[1] >= next_frame))) {
            break;
        }
        next_frame = (int)h[1];
        next_plane = (int)h[2];
        w->planes++;
        if (w->want && next_frame == w->frame && next_plane == w->plane) {
            w->found_off = pos + STREAM_HEADER;
            w->found_len = h[3];
        }
        pos += (STREAM_HEADER + h[3] + STREAM_SECTOR - 1) / STREAM_SECTOR * STREAM_SECTOR;
        if (++next_plane == 4) {
            next_plane = 0;
            next_frame++;
        }
    }
    w->end = pos;
    w->run_id = run_id;
    if (!found_good) {
        w->found_off = -1;  // not a frame, whatever is there
    }
}

// Send len bytes of fd from off.
static esp_err_t send_range(httpd_req_t *req, int fd, off_t off, off_t len)
{
    static uint8_t buf[SERVE_CHUNK];
    esp_err_t err = ESP_OK;
    if (lseek(fd, off, SEEK_SET) != off) {
        return ESP_FAIL;
    }
    while (err == ESP_OK && len > 0) {
        ssize_t n = read(fd, buf, len < (off_t)sizeof(buf) ? (size_t)len : sizeof(buf));
        if (n <= 0) {
            break;
        }
        err = httpd_resp_send_chunk(req, (const char *)buf, n);
        len -= n;
    }
    return err == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : err;
}

// GET <stream without .p4s>/ lists its planes and its log; GET <stream without .p4s>/NNN_P.jpg
// serves one plane, and <stream without .p4s>/log.txt the log records' text in order.
static bool serve_stream_view(httpd_req_t *req, const char *path)
{
    static char stream[CONFIG_HTTPD_MAX_URI_LEN + 32];
    const char *slash = strrchr(path, '/');
    struct stat st;
    // path is either the view directory itself or one plane inside it.
    snprintf(stream, sizeof(stream), "%s.p4s", path);
    bool listing = stat(stream, &st) == 0;
    int frame = -1, plane = -1;
    if (!listing && slash) {
        snprintf(stream, sizeof(stream), "%.*s.p4s", (int)(slash - path), path);
        char name[8];
        if (stat(stream, &st) == 0 && strcmp(slash + 1, "log.txt") == 0) {
            int fd = open(stream, O_RDONLY);
            if (fd < 0) {
                httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
                return true;
            }
            httpd_resp_set_type(req, "text/plain");
            stream_walk_t w = {.log = req};
            stream_walk(fd, &w, NULL);
            httpd_resp_send_chunk(req, NULL, 0);
            close(fd);
            return true;
        }
        if (stat(stream, &st) != 0 || sscanf(slash + 1, "%d_%7[^.].jpg", &frame, name) != 2) {
            return false;
        }
        for (int i = 0; i < 4; i++) {
            if (strcmp(name, STREAM_PLANES[i]) == 0) {
                plane = i;
            }
        }
        if (plane < 0) {
            return false;
        }
    } else if (!listing) {
        return false;
    }
    int fd = open(stream, O_RDONLY);
    if (fd < 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
        return true;
    }
    stream_walk_t w = {.want = listing ? NULL : "plane", .frame = frame, .plane = plane};
    if (listing) {
        httpd_resp_set_type(req, "text/plain");
        stream_walk(fd, &w, req);
        static char line[48];
        int n = snprintf(line, sizeof(line), "log.txt %lu\n", (unsigned long)w.log_bytes);
        httpd_resp_send_chunk(req, line, n);
        httpd_resp_send_chunk(req, NULL, 0);
    } else {
        stream_walk(fd, &w, NULL);
        if (w.found_off < 0) {
            httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such plane in the stream");
        } else {
            httpd_resp_set_type(req, "image/jpeg");
            send_range(req, fd, w.found_off, w.found_len);
        }
    }
    close(fd);
    return true;
}

// The handler's buffers are static: safe while the server runs one worker task, as
// HTTPD_DEFAULT_CONFIG sets it. Giving the server more tasks needs them per request.
static esp_err_t serve_get(httpd_req_t *req)
{
    if (s_want) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "recording\n");
    }
    static char path[CONFIG_HTTPD_MAX_URI_LEN + 16];
    snprintf(path, sizeof(path), MOUNT_POINT "%s", req->uri);
    char *q = strchr(path, '?');
    if (q) {
        *q = 0;
    }
    size_t len = strlen(path);
    if (len > strlen(MOUNT_POINT) && path[len - 1] == '/') {
        path[len - 1] = 0;
    }
    struct stat st;
    if (strstr(path, "..")) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such file");
        return ESP_OK;
    }
    if (stat(path, &st) != 0) {
        if (!serve_stream_view(req, path)) {
            httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such file");
        }
        return ESP_OK;
    }
    if (S_ISDIR(st.st_mode)) {
        httpd_resp_set_type(req, "text/plain");
        DIR *d = opendir(path);
        struct dirent *e;
        static char line[320], child[CONFIG_HTTPD_MAX_URI_LEN + 300];
        while (d && (e = readdir(d)) != NULL) {
            snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
            struct stat cs = {0};
            bool dir = stat(child, &cs) == 0 && S_ISDIR(cs.st_mode);
            int n = snprintf(line, sizeof(line), "%s%s %ld\n", e->d_name, dir ? "/" : "",
                             dir ? 0L : (long)cs.st_size);
            httpd_resp_send_chunk(req, line, n);
        }
        if (d) {
            closedir(d);
        }
        return httpd_resp_send_chunk(req, NULL, 0);
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
        return ESP_OK;
    }
    httpd_resp_set_type(req, "application/octet-stream");
    off_t size = st.st_size;
    size_t plen = strlen(path);
    if (plen > 4 && strcmp(path + plen - 4, ".p4s") == 0) {
        // A stream is preallocated to its run's full size; send it only up to its end.
        stream_walk_t w = {0};
        stream_walk(fd, &w, NULL);
        size = w.end;
    }
    esp_err_t err = send_range(req, fd, 0, size);
    close(fd);
    return err;
}

static esp_err_t serve_delete(httpd_req_t *req)
{
    static char path[CONFIG_HTTPD_MAX_URI_LEN + 16];
    snprintf(path, sizeof(path), MOUNT_POINT "%s", req->uri);
    size_t n = strlen(path);
    bool ours = strncmp(path, RUN_DIR "/", sizeof(RUN_DIR)) == 0 && !strstr(path, "..") && n > 4 &&
                strcmp(path + n - 4, ".p4s") == 0 && strcmp(path, NEXT_PATH) != 0;
    if (s_want || !ours || unlink(path) != 0) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "recording, or no such recording");
        return ESP_OK;
    }
    return httpd_resp_sendstr(req, "deleted\n");
}

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const ip_event_got_ip_t *e = data;
    record("RESULT test=\"ethernet\" ip=" IPSTR " serving=" MOUNT_POINT, IP2STR(&e->ip_info.ip));
}

static void serve_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&netif_cfg);
    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_esp32_emac_config_t emac_cfg = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr = ETH_PHY_ADDR;
    phy_cfg.reset_gpio_num = ETH_PHY_RST_GPIO;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_cfg, &mac_cfg);
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_cfg);
    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth = NULL;
    if (!mac || !phy || esp_eth_driver_install(&eth_cfg, &eth) != ESP_OK) {
        record("RESULT test=\"ethernet\" failed=\"driver install\"");
        return;
    }
    ESP_ERROR_CHECK(esp_netif_attach(netif, esp_eth_new_netif_glue(eth)));
    uint8_t m[6] = {0};
    esp_read_mac(m, ESP_MAC_ETH);
    static char host[32];
    snprintf(host, sizeof(host), "campod-p4-%02x%02x%02x", m[3], m[4], m[5]);
    ESP_ERROR_CHECK(esp_netif_set_hostname(netif, host));
    record("RESULT test=\"ethernet\" hostname=%s mac=%02x:%02x:%02x:%02x:%02x:%02x", host, m[0],
           m[1], m[2], m[3], m[4], m[5]);
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_got_ip, NULL));
    ESP_ERROR_CHECK(esp_eth_start(eth));

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = 8192;
    httpd_handle_t srv = NULL;
    if (httpd_start(&srv, &cfg) != ESP_OK) {
        record("RESULT test=\"http\" failed=\"start\"");
        return;
    }
    httpd_uri_t get = {.uri = "/*", .method = HTTP_GET, .handler = serve_get};
    httpd_register_uri_handler(srv, &get);
    httpd_uri_t del = {.uri = "/*", .method = HTTP_DELETE, .handler = serve_delete};
    httpd_register_uri_handler(srv, &del);
}

// ---- What the CAN node asks of the pod, in its task.

static uint8_t on_capture(bool start, const char *id, char reason[91])
{
    if (!start) {
        s_want = false;
        return CAMPOD_CAPTURE_RESPONSE_OK;
    }
    if (pod_node_updating()) {
        snprintf(reason, 91, "taking an update");
        return CAMPOD_CAPTURE_RESPONSE_ERROR_BUSY;
    }
    if (s_unable) {
        snprintf(reason, 91, "%s", s_unable);
        return CAMPOD_CAPTURE_RESPONSE_ERROR_NOT_ABLE;
    }
    if (id[0] == 0 || strcmp(id, "next") == 0 ||
        strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != strlen(id)) {
        snprintf(reason, 91, "a stream id is letters, digits, - and _");
        return CAMPOD_CAPTURE_RESPONSE_ERROR_BAD_ID;
    }
    if (s_want || s_state != CAMPOD_PODSTATUS_IDLE) {
        if (s_want && strcmp(id, s_stream_id) == 0) {
            return CAMPOD_CAPTURE_RESPONSE_OK;
        }
        snprintf(reason, 91, "%s %s", s_want ? "recording" : "still finishing", s_stream_id);
        return CAMPOD_CAPTURE_RESPONSE_ERROR_BUSY;
    }
    snprintf(s_stream_id, sizeof(s_stream_id), "%s", id);
    s_want = true;
    return CAMPOD_CAPTURE_RESPONSE_OK;
}

static void on_time(uint64_t utc_us, uint64_t at_us)
{
    taskENTER_CRITICAL(&s_time_mux);
    int64_t pulse_us = s_pulse_us;
    uint32_t pulse = s_pulse;
    taskEXIT_CRITICAL(&s_time_mux);
    int64_t since = (int64_t)at_us - pulse_us;
    if (pulse_us == 0 || since < 0 || since > 1500000) {
        return;  // no pulse to name
    }
    int64_t at_pulse = (int64_t)utc_us - since;
    uint32_t second_of_0 = (uint32_t)((at_pulse + 500000) / 1000000) - pulse;
    bool changed;
    taskENTER_CRITICAL(&s_time_mux);
    changed = !s_time_known || second_of_0 != s_second_of_0;
    s_second_of_0 = second_of_0;
    s_time_known = true;
    taskEXIT_CRITICAL(&s_time_mux);
    if (changed) {
        // The remainder is the message's time on the way, and any error of the sender's clock.
        record("time pulse=%lu is second=%lu remainder_ms=%.1f", (unsigned long)pulse,
               (unsigned long)(second_of_0 + pulse),
               (at_pulse - (int64_t)(second_of_0 + pulse) * 1000000) / 1000.0);
    }
}

static temperature_sensor_handle_t s_chip_temp;
static bool s_held_back;  // on the bus and nothing else: base.h

static void on_status(struct campod_PodStatus *p)
{
    label_t l = s_last_label;
    p->state = s_state;
    p->card_mounted = s_card_mounted;
    p->camera_streaming = s_streaming;
    p->time_known = s_time_known;
    p->reserving = s_reserving;
    p->image_on_trial = base_on_trial();
    p->held_back = s_held_back;
    p->sensor_frame = l.sensor_frame;
    p->second = l.second;
    p->offset_us = l.err_us;
    p->frame_lines = (uint16_t)s_last_lines;
    p->exposure_lines = (uint16_t)l.exposure_lines;
    p->gain_code = (uint16_t)s_gain_code;
    p->frames_good = (uint32_t)s_commits[COMMIT_GOOD];
    p->frames_overwritten = (uint16_t)s_commits[COMMIT_OVERWRITTEN];
    p->frames_never_split = (uint16_t)s_commits[COMMIT_NEVER_SPLIT];
    p->frames_not_written = (uint16_t)s_commits[COMMIT_NOT_WRITTEN];
    p->files = (uint16_t)s_files;
    p->slowest_write_ms = (uint16_t)(s_slowest_ms > UINT16_MAX ? UINT16_MAX : s_slowest_ms);
    s_slowest_ms = 0;
    p->buffer_peak_percent = s_ring_cap ? (uint8_t)(s_peak_since * 100 / s_ring_cap) : 0;
    s_peak_since = s_used;
    p->card_free_mb = s_free_mb;
    p->odd_pulses = (uint16_t)s_lock.odd_pulses;
    p->bus_errors = can_bus_errors();
    p->reset_reason = (uint8_t)esp_reset_reason();
    float c = 0;
    if (s_chip_temp && temperature_sensor_get_celsius(s_chip_temp, &c) == ESP_OK) {
        p->chip_celsius = (int8_t)lrintf(c);
    }
}

static uint64_t last_pulse_us(void)
{
    taskENTER_CRITICAL(&s_time_mux);
    int64_t t = s_pulse_us;
    taskEXIT_CRITICAL(&s_time_mux);
    return (uint64_t)t;
}

static const char *on_update(void)
{
    return s_want || s_state != CAMPOD_PODSTATUS_IDLE ? "recording" : base_update_begin();
}

static jpeg_encoder_handle_t s_enc;
static uint8_t *s_plane;

// From a start to its stop, or to something failing.
static void record_stream(void)
{
    s_state = CAMPOD_PODSTATUS_WAITING;
    // The reserved file, and the time: a frame is recorded only once its second is known.
    while (s_want && xSemaphoreTake(s_reserve_done, pdMS_TO_TICKS(100)) != pdTRUE) {
    }
    if (!s_want) {
        s_state = CAMPOD_PODSTATUS_IDLE;
        return;
    }
    label_t label, newer;
    do {
        xQueueReset(s_label_q);
        while (s_want && xQueueReceive(s_label_q, &label, pdMS_TO_TICKS(100)) != pdTRUE) {
        }
    } while (s_want && label.second == 0);
    if (!s_want) {
        xSemaphoreGive(s_reserve_done);  // the file is still there for the next start
        s_state = CAMPOD_PODSTATUS_IDLE;
        return;
    }
    xQueueSendToFront(s_label_q, &label, 0);  // the first frame to record

    // A new recording, or the next file of one that was cut short.
    s_run_id = esp_random() | 1;
    s_part = 0;
    char path[PATH_BYTES];
    struct stat st;
    for (part_path(0, path); stat(path, &st) == 0; part_path(s_part, path)) {
        s_part++;
    }
    ring_reset();
    s_npending = 0;
    memset(s_commits, 0, sizeof(s_commits));
    memset(s_wstat, 0, sizeof(s_wstat));
    s_write_us = s_worst_write_us = 0;
    s_bytes_written = 0;
    s_frames_written = 0;
    s_write_failure = NULL;
    s_log_seq = 0;
    s_files = 0;
    s_split_wait_in_us = s_split_ext_us = s_split_wait_out_us = 0;
    const char *failure = take_next() ? NULL : "no file";
    s_state = CAMPOD_PODSTATUS_RECORDING;
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    record("RESULT test=\"start\" stream=%s part=%d run_id=%08lx board=%02x%02x%02x%02x%02x%02x second=%lu",
           s_stream_id, s_part, (unsigned long)s_run_id, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
           (unsigned long)label.second);
    for (size_t i = 0; i < sizeof(SETTINGS) / sizeof(SETTINGS[0]); i++) {
        log_line("setting %s=%ld", SETTINGS[i].name, (long)*SETTINGS[i].value);
    }
    if (!failure) {
        log_flush();
    }

    // Each frame: wait for its end, split and encode its four planes, push them to the
    // writer. The next frame starts arriving about one period less the readout after
    // this one ended; the split has to be done by then.
    int processed = 0, dropped = 0, overrun = 0;
    int64_t compute_us = 0, worst_compute_us = 0, wait_us = 0, worst_split_us = 0;
    int64_t last_flush = esp_timer_get_time();
    s_check_bad = 0;
    while (s_want && !failure && !s_write_failure) {
        if (xQueueReceive(s_label_q, &label, pdMS_TO_TICKS(3000)) != pdTRUE) {
            failure = "no frame within 3 s";
            break;
        }
        // Frames that ended while the last one was being handled are lost, and said to be.
        while (xQueueReceive(s_label_q, &newer, 0) == pdTRUE) {
            rec_t r = {.frame = REC_LOST, .label = label};
            xQueueSend(s_rec_q, &r, portMAX_DELAY);
            label = newer;
            dropped++;
        }
        int64_t end = label.end_us, t0 = esp_timer_get_time();
        bool overwritten = false;
        int64_t frame_wait = 0, split_done = 0;
        uint32_t plane_len[4] = {0};
        jpeg_encode_cfg_t cfg = {.width = PLANE_W, .height = PLANE_H,
                                 .src_type = JPEG_ENCODE_IN_FORMAT_GRAY,
                                 .sub_sample = JPEG_DOWN_SAMPLING_GRAY,
                                 .image_quality = (uint32_t)s_set_quality};
        for (unsigned p = 0; p < 4 && !failure; p++) {
            split_raw10_plane(s_raw, s_plane, p);
            split_done = esp_timer_get_time();
            if (split_done - end > label.window_us) {
                // The next frame has been arriving over this one: what is split is not to be used.
                overwritten = true;
                rec_t r = {.frame = REC_VOID, .plane = (int)p, .num = processed, .label = label};
                xQueueSend(s_rec_q, &r, portMAX_DELAY);
                break;
            }
            if (processed == 0) {
                s_check_bad += check_plane(s_raw, s_plane, p);
            }
            rec_t r = {.frame = processed, .plane = (int)p, .label = label,
                       .pre = p == 0 ? COMMIT_BYTES : 0};
            size_t room = 0;
            r.off = ring_reserve(&room, &frame_wait);
            if (jpeg_encoder_process(s_enc, &cfg, s_plane, PLANE_BYTES, s_ring + r.off + r.pre + PLANE_HEADER,
                                     room - r.pre - PLANE_HEADER, &r.len) != ESP_OK) {
                failure = "encode";
                break;
            }
            // Padded, the record carries whatever the ring held after the JPEG, which a decoder ignores.
            r.len = r.len < (uint32_t)s_set_plane_min ? (uint32_t)s_set_plane_min : r.len;
            uint32_t *hdr = (uint32_t *)(s_ring + r.off + r.pre);
            memset(hdr, 0, PLANE_HEADER);
            memcpy(hdr, "P4PL", 4);
            hdr[1] = (uint32_t)processed;
            hdr[2] = p;
            hdr[3] = r.len;
            hdr[4] = s_run_id;
            hdr[5] = label.sensor_frame;
            hdr[6] = label.pulse;
            hdr[7] = label.second;
            esp_cache_msync(hdr, PLANE_HEADER, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
            plane_len[p] = r.len;
            ring_push(&r, p == 0);
        }
        // Gain for a later frame, from this one, while the buffer still holds it. The CPU
        // reads it through the cache, so the DMA'd frame is synced first.
        unsigned med = 0;
        if (!overwritten) {
            esp_cache_msync(s_raw, FRAME_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
            med = green_median(s_raw);
            double signal = med > 72 ? med - 64.0 : 8.0;
            s_gain_code = code_of(gain_of(s_gain_code) * (256.0 - 64.0) / signal);
            write16(REG_ANALOG_GAIN, (uint16_t)s_gain_code);
        }
        overrun += overwritten;
        int64_t split_us = split_done - end, c = esp_timer_get_time() - t0 - frame_wait;
        worst_split_us = split_us > worst_split_us ? split_us : worst_split_us;
        compute_us += c;
        worst_compute_us = c > worst_compute_us ? c : worst_compute_us;
        wait_us += frame_wait;
        log_line("frame %d sensor_frame=%lu end_us=%lld split_done_ms=%.1f compute_ms=%.1f ring_wait_ms=%.1f "
                 "gain_code=%u green_median=%u planes=%lu,%lu,%lu,%lu dropped=%d overrun=%d",
                 processed, (unsigned long)label.sensor_frame, (long long)end, split_us / 1000.0, c / 1000.0,
                 frame_wait / 1000.0, s_gain_code, med, (unsigned long)plane_len[0],
                 (unsigned long)plane_len[1], (unsigned long)plane_len[2], (unsigned long)plane_len[3],
                 dropped, overrun);
        if (esp_timer_get_time() - last_flush >= LOG_FLUSH_US) {
            log_flush();
            last_flush = esp_timer_get_time();
        }
        processed++;
    }
    failure = failure ? failure : s_write_failure;
    int n = processed ? processed : 1, w = s_frames_written ? s_frames_written : 1;
    log_line("RESULT test=\"stop\" failure=\"%s\" frames=%d dropped=%d overrun=%d written=%d "
             "compute_ms_mean=%.1f compute_ms_max=%.1f split_done_ms_max=%.0f ring_wait_ms_total=%.0f "
             "write_ms_mean=%.1f write_ms_max=%.1f bytes_per_frame=%llu check_sampled_wrong=%u stamps_lost=%u "
             "write_errors=%d log_lines_dropped=%u",
             failure ? failure : "", processed, dropped, overrun, s_frames_written, compute_us / 1000.0 / n,
             worst_compute_us / 1000.0, worst_split_us / 1000.0, wait_us / 1000.0, s_write_us / 1000.0 / w,
             s_worst_write_us / 1000.0, (unsigned long long)(s_bytes_written / w), s_check_bad, s_stamps_lost,
             s_lock.write_errors, s_log_dropped);
    log_flush();
    rec_t stop = {.frame = REC_STOP};
    xQueueSend(s_rec_q, &stop, portMAX_DELAY);
    xSemaphoreTake(s_writer_done, portMAX_DELAY);
    record("RESULT test=\"stopped\" stream=%s files=%d good=%d overwritten=%d never_split=%d not_written=%d "
           "failure=\"%s\"", s_stream_id, s_files, s_commits[COMMIT_GOOD], s_commits[COMMIT_OVERWRITTEN],
           s_commits[COMMIT_NEVER_SPLIT], s_commits[COMMIT_NOT_WRITTEN], failure ? failure : "");
    s_want = false;
    if (s_reserve_due) {
        s_reserve_due = false;
        xSemaphoreGive(s_reserve_go);
    }
    s_state = CAMPOD_PODSTATUS_IDLE;
}

void app_main(void)
{
    usb_serial_jtag_driver_config_t usj = {.tx_buffer_size = 32 * 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usj));
    usb_serial_jtag_vfs_use_driver();
    ESP_LOGI(TAG, "start");
    // The bus before anything that can fail.
    s_held_back = base_start();
    temperature_sensor_config_t temp_cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&temp_cfg, &s_chip_temp) != ESP_OK ||
        temperature_sensor_enable(s_chip_temp) != ESP_OK) {
        s_chip_temp = NULL;
    }
    pod_node_config_t node = {.capture = on_capture, .time = on_time, .status = on_status,
                              .last_pulse_us = last_pulse_us, .update_begin = on_update,
                              .settings = SETTINGS, .nsettings = sizeof(SETTINGS) / sizeof(SETTINGS[0])};
    can_bus_start(&node);
    {
        const esp_app_desc_t *app = esp_app_get_description();
        char sha[17];
        esp_app_get_elf_sha256(sha, sizeof(sha));
        esp_chip_info_t chip;
        esp_chip_info(&chip);
        // In esp_reset_reason_t's order (IDF v6.1.1).
        static const char *REASONS[] = {"unknown", "power-on", "external", "software", "panic",
                                        "interrupt-watchdog", "task-watchdog", "watchdog",
                                        "deep-sleep", "brownout", "sdio", "usb", "jtag",
                                        "efuse", "power-glitch", "cpu-lockup"};
        int rr = (int)esp_reset_reason();
        log_line("boot reset_reason=%s(%d) app=%s version=%s idf=%s elf_sha256=%s chip_rev=%u.%u",
                 rr >= 0 && rr < (int)(sizeof(REASONS) / sizeof(REASONS[0])) ? REASONS[rr] : "?",
                 rr, app->project_name, app->version, app->idf_ver, sha, chip.revision / 100,
                 chip.revision % 100);
    }

    if (s_held_back) {
        s_unable = "held back after quick resets; restart to try again";
        record("RESULT test=\"held back\"");
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }

    // Card first: power-cycle, mount (SDR50, else high speed), 16-beat SD DMA burst.
    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = SD_IO_LDO_CHAN};
    sd_pwr_ctrl_handle_t pwr = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr));
    // At power-on the board has already switched the card on: R11 holds FET1's gate low, so the
    // card comes up with the 3.3 V rail. Any other reset leaves the card as the last run had it.
    bool cold = esp_reset_reason() == ESP_RST_POWERON;
    if (!cold) {
        power_cycle_card(pwr);
    }
    record("RESULT test=\"card power\" cycled=%d", !cold);
    sdmmc_card_t *card = mount_card(pwr, true);
    if (!card) {
        power_cycle_card(pwr);
        card = mount_card(pwr, false);
    }
    s_card_mounted = card != NULL;

    // Camera I2C, chip ID, sensor setup.
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT, .i2c_port = -1, .sda_io_num = CAM_SDA,
        .scl_io_num = CAM_SCL, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    i2c_device_config_t dev_cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                   .device_address = IMX708_ADDR, .scl_speed_hz = 400000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &s_cam));
    uint8_t id[2] = {0};
    bool ok = card && read_n(REG_CHIP_ID, id, 2) == ESP_OK && (id[0] << 8 | id[1]) == 0x0708;
    record("RESULT test=\"setup\" card=%d chip_id=0x%02x%02x", card != NULL, id[0], id[1]);
    ok = ok && sensor_setup();

    // Buffers: the frame, a plane, then the ring in what is left.
    s_raw = heap_caps_aligned_calloc(128, 1, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    jpeg_encode_memory_alloc_cfg_t in_cfg = {.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER};
    jpeg_encode_memory_alloc_cfg_t out_cfg = {.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
    size_t plane_cap = 0;
    s_plane = jpeg_alloc_encoder_mem(PLANE_BYTES, &in_cfg, &plane_cap);
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    size_t want = largest > 512u * 1024u ? largest - 512u * 1024u : 0;
    s_ring = want ? jpeg_alloc_encoder_mem(want, &out_cfg, &s_ring_cap) : NULL;
    ok = ok && s_raw && s_plane && s_ring && split_init();
    record("RESULT test=\"memory\" frame=%d plane=%d ring_MB=%.1f", s_raw != NULL, s_plane != NULL,
           s_ring_cap / 1e6);

    jpeg_encode_engine_cfg_t eng_cfg = {.timeout_ms = 5000};
    ESP_ERROR_CHECK(jpeg_new_encoder_engine(&eng_cfg, &s_enc));

    s_label_q = xQueueCreate(64, sizeof(label_t));
    s_rec_q = xQueueCreate(16, sizeof(rec_t));
    s_space = xSemaphoreCreateCounting(1000, 0);
    s_writer_done = xSemaphoreCreateBinary();
    s_reserve_go = xSemaphoreCreateBinary();
    s_reserve_done = xSemaphoreCreateBinary();
    if (card) {
        mkdir(RUN_DIR, 0775);
        xTaskCreatePinnedToCore(writer_task, "sd_writer", 6144, NULL, 5, NULL, 1);
        xTaskCreatePinnedToCore(reserve_task, "reserve", 6144, NULL, 3, NULL, 1);
        xSemaphoreGive(s_reserve_go);
    }
    esp_cam_ctlr_handle_t cam = ok ? camera_start() : NULL;
    if (cam) {
        // From here the camera runs, and is held on the pulse, whether or not anything is recorded.
        lock_start();
        ESP_ERROR_CHECK(esp_cam_ctlr_start(cam));
        s_streaming = true;
        ESP_ERROR_CHECK(write8(REG_MODE_SELECT, 1));
    }
    s_unable = !card ? "the card did not mount" : !cam ? "the camera did not start" : NULL;
    record("RESULT test=\"ready\" unable=\"%s\" at_ms=%.0f", s_unable ? s_unable : "",
           esp_timer_get_time() / 1000.0);
    if (card) {
        serve_start();
    }

    for (int64_t said = 0;; vTaskDelay(pdMS_TO_TICKS(50))) {
        if (s_want) {
            record_stream();
        }
        if (esp_timer_get_time() - said > 10000000) {
            said = esp_timer_get_time();
            printf("idle: node %u frame %lu second %lu offset_us %.1f\n", pod_node_id(),
                   (unsigned long)s_last_label.sensor_frame, (unsigned long)s_last_label.second,
                   s_last_label.err_us);
        }
    }
}
