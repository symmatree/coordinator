// IMX708 bring-up on the Olimex ESP32-P4-DevKit: full-resolution RAW10 through the CSI receiver,
// with no ISP, from a sensor test pattern whose bytes are known.
//
// 1. Scans the camera I2C bus and reads the chip ID (0x0016, expected 0x0708 at 0x1A).
// 2. Writes the register sequence from the regs partition (make_regs.py, which builds it from
//    Raspberry Pi's driver), then the controls the driver sets after it: frame length,
//    exposure, gains, orientation and a test pattern.
// 3. Streams 4608x2592 RAW10 over two lanes at 900 Mbps into two PSRAM frame buffers in
//    turn, freezes one, and checks it: for the solid-colour pattern every 5-byte group of a
//    row should be the same, two values a row alternating; for PN9 it prints a sample.
//
// The camera's I2C is GPIO7 (SDA) and GPIO8 (SCL), as in Olimex's camera_spi_lcd example; on
// the Rev F schematic the connector's IO0 (the Pi camera module's power enable) and IO1 are
// pulled up, not wired to a GPIO, so the module is powered whenever the board is. The MIPI
// PHY runs from LDO VO3 at 2.5 V.

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "driver/isp.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_cache.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/mipi_csi_bridge_struct.h"
#include "soc/isp_struct.h"
#include "soc/mipi_csi_host_struct.h"

static const char *TAG = "imx708_bench";

#define CAM_SDA 7
#define CAM_SCL 8
#define MIPI_PHY_LDO_CHAN 3
#define MIPI_PHY_LDO_MV 2500

#define IMX708_ADDR 0x1A
#define REG_CHIP_ID 0x0016
#define CHIP_ID 0x0708
#define REG_MODE_SELECT 0x0100
#define REG_ORIENTATION 0x0101
#define REG_EXPOSURE 0x0202
#define REG_ANALOG_GAIN 0x0204
#define REG_DIGITAL_GAIN 0x020e
#define REG_FRAME_LENGTH 0x0340
#define REG_TEST_PATTERN 0x0600
#define REG_TP_R 0x0602
#define REG_TP_GR 0x0604
#define REG_TP_B 0x0606
#define REG_TP_GB 0x0608
#define TP_SOLID 1
#define TP_PN9 4
#define TP_OFF 0

// The full-resolution mode, and the driver's defaults for the controls it applies after the
// register tables (imx708.c: vblank_default 58, IMX708_EXPOSURE_DEFAULT, ANA_GAIN_MIN,
// DGTL_GAIN_DEFAULT).
#define WIDTH 4608u
#define HEIGHT 2592u
#define FRAME_LENGTH (HEIGHT + 58u)
#define EXPOSURE_LINES 0x640u
#define ANALOG_GAIN 112u
#define DIGITAL_GAIN 0x100u
#define LANE_MBPS 900  // link_450Mhz_regs: 450 MHz DDR
#define LINE_BYTES (WIDTH * 10u / 8u)
#define FRAME_BYTES (LINE_BYTES * HEIGHT)  // 14,929,920
#define GUARD_BYTES 4096u
#define CSI_DT_RAW10 0x2b

// Solid-colour values, distinct in every bit position that RAW10 packing splits.
static const uint16_t TP_VALUES[4] = {0x155, 0x2aa, 0x0f0, 0x30f};  // R, Gr, B, Gb

#define MAX_LINES 64
static char s_lines[MAX_LINES][240];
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
    printf("%s\n", s_lines[s_nlines++]);
}

static i2c_master_dev_handle_t s_cam;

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

// Frame buffers: the CSI DMA fills A and B in turn until s_freeze is set; from then it gets only
// B, so once two more frames have finished, any frame that was going into A is done and A
// holds a whole frame.
static uint8_t *s_buf[2];
static volatile bool s_freeze;
static volatile int s_next, s_frames, s_after_freeze;
static volatile int64_t s_first_us, s_last_us;
static SemaphoreHandle_t s_a_ready;

static bool on_get_new_trans(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *u)
{
    int i = s_freeze ? 1 : s_next;
    s_next ^= 1;
    t->buffer = s_buf[i];
    t->buflen = FRAME_BYTES;
    return false;
}

static bool on_trans_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *u)
{
    int64_t now = esp_timer_get_time();
    if (s_frames++ == 0) {
        s_first_us = now;
    }
    s_last_us = now;
    BaseType_t woken = pdFALSE;
    if (s_freeze && ++s_after_freeze == 2) {
        xSemaphoreGiveFromISR(s_a_ready, &woken);
    }
    return woken == pdTRUE;
}

static void hex_row(const char *what, const uint8_t *p)
{
    char s[3 * 20 + 1];
    for (int i = 0; i < 20; i++) {
        sprintf(s + 3 * i, "%02x ", p[i]);
    }
    record("%s %s", what, s);
}

// One RAW10 group: four pixels' high bytes, then their low two bits, pixel 0 lowest.
static void pack4(const uint16_t px[4], uint8_t out[5])
{
    out[4] = 0;
    for (int i = 0; i < 4; i++) {
        out[i] = px[i] >> 2;
        out[4] |= (px[i] & 3) << (2 * i);
    }
}

static void check_solid(const uint8_t *f)
{
    // Expected: even rows R,Gr,R,Gr..., odd rows Gb,B,... or any of the orders a flip makes;
    // report the first group of each row parity, and how many groups match it.
    unsigned rows_uniform[2] = {0, 0};
    uint64_t groups_off = 0;
    for (unsigned y = 0; y < HEIGHT; y++) {
        const uint8_t *row = f + (size_t)y * LINE_BYTES;
        const uint8_t *ref = f + (size_t)(y & 1) * LINE_BYTES;
        unsigned off = 0;
        for (unsigned g = 0; g < LINE_BYTES; g += 5) {
            off += memcmp(row + g, ref, 5) != 0;
        }
        groups_off += off;
        rows_uniform[y & 1] += off == 0;
    }
    uint8_t want[4][5];
    const uint16_t combos[4][4] = {
        {TP_VALUES[0], TP_VALUES[1], TP_VALUES[0], TP_VALUES[1]},  // R Gr
        {TP_VALUES[1], TP_VALUES[0], TP_VALUES[1], TP_VALUES[0]},  // Gr R
        {TP_VALUES[3], TP_VALUES[2], TP_VALUES[3], TP_VALUES[2]},  // Gb B
        {TP_VALUES[2], TP_VALUES[3], TP_VALUES[2], TP_VALUES[3]},  // B Gb
    };
    for (int i = 0; i < 4; i++) {
        pack4(combos[i], want[i]);
    }
    const char *names[4] = {"R,Gr", "Gr,R", "Gb,B", "B,Gb"};
    const char *row0 = "none", *row1 = "none";
    for (int i = 0; i < 4; i++) {
        if (memcmp(f, want[i], 5) == 0) {
            row0 = names[i];
        }
        if (memcmp(f + LINE_BYTES, want[i], 5) == 0) {
            row1 = names[i];
        }
    }
    record("RESULT test=\"solid colour\" rows_uniform_even=%u rows_uniform_odd=%u of=%u "
           "groups_differing=%llu row0=%s row1=%s",
           rows_uniform[0], rows_uniform[1], HEIGHT / 2, (unsigned long long)groups_off, row0,
           row1);
}

static bool guard_intact(const uint8_t *f)
{
    for (unsigned i = 0; i < GUARD_BYTES; i++) {
        if (f[FRAME_BYTES + i] != 0xa5) {
            return false;
        }
    }
    return true;
}

// Software reset (the module's power and reset are not wired to the P4, so a board reset
// leaves the sensor as the last run left it, and a sensor taken to standby did not stream
// again), then the register partition and the controls the driver applies after it.
static bool sensor_setup(void)
{
    uint8_t fc = 0;
    read_n(0x0005, &fc, 1);
    if (write8(0x0103, 1) != ESP_OK) {
        record("RESULT test=\"software reset\" failed=\"i2c\"");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    uint8_t fc_after = 0, mode = 0;
    read_n(0x0005, &fc_after, 1);
    read_n(REG_MODE_SELECT, &mode, 1);
    record("RESULT test=\"software reset\" frame_count_before=%u after=%u mode_select=%u", fc,
           fc_after, mode);
    if (write8(REG_MODE_SELECT, 0) != ESP_OK || !write_reg_partition()) {
        return false;
    }
    return write16(REG_FRAME_LENGTH, FRAME_LENGTH) == ESP_OK &&
           write16(REG_EXPOSURE, EXPOSURE_LINES) == ESP_OK &&
           write16(REG_ANALOG_GAIN, ANALOG_GAIN) == ESP_OK &&
           write16(REG_DIGITAL_GAIN, DIGITAL_GAIN) == ESP_OK &&
           write8(REG_ORIENTATION, 0) == ESP_OK && write16(REG_TP_R, TP_VALUES[0]) == ESP_OK &&
           write16(REG_TP_GR, TP_VALUES[1]) == ESP_OK &&
           write16(REG_TP_B, TP_VALUES[2]) == ESP_OK && write16(REG_TP_GB, TP_VALUES[3]) == ESP_OK;
}

// Send the frozen frame over the console as base64 between marker lines, with its length and
// CRC-32, for get_frame.py on the host.
static void dump_frame(const uint8_t *f, size_t n, unsigned first_row, unsigned rows)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static char line[4 * 1024 + 8];  // 3 KB of input a line, as base64, and the newline
    uint32_t crc = esp_rom_crc32_le(0, f, n);
    printf("\nP4FRAME BEGIN width=%u height=%u first_row=%u rows=%u format=RAW10 bytes=%u "
           "crc32=%08lx\n",
           WIDTH, HEIGHT, first_row, rows, (unsigned)n, (unsigned long)crc);
    for (size_t off = 0; off < n; off += 3 * 1024) {
        size_t len = n - off < 3 * 1024 ? n - off : 3 * 1024;
        size_t o = 0;
        for (size_t i = 0; i < len; i += 3) {
            uint32_t v = (uint32_t)f[off + i] << 16;
            if (i + 1 < len) v |= (uint32_t)f[off + i + 1] << 8;
            if (i + 2 < len) v |= f[off + i + 2];
            line[o++] = b64[v >> 18 & 63];
            line[o++] = b64[v >> 12 & 63];
            line[o++] = i + 1 < len ? b64[v >> 6 & 63] : '=';
            line[o++] = i + 2 < len ? b64[v & 63] : '=';
        }
        line[o++] = '\n';
        // Straight to the USB Serial/JTAG driver's ring, which blocks this task (not the CPU)
        // while the host drains it.
        usb_serial_jtag_write_bytes(line, o, portMAX_DELAY);
    }
    fflush(stdout);
    printf("P4FRAME END\n");
    fflush(stdout);
}

// Exposure and analog gain for the image, as the campods run (containers/campod-camera:
// CAMPOD_STILL_MAX_EXPOSURE_US 1000, gain left to auto-exposure): the shutter pinned at 1 ms
// (38 lines of 26.29 us) and the gain set from the last frame. IMX708 analog gain is
// 1024 / (1024 - code), code 112-960 (1.12x-16x).
#define STILL_EXPOSURE_LINES 38u
#define GAIN_CODE_MIN 112
#define GAIN_CODE_MAX 960
static unsigned s_exposure_lines = EXPOSURE_LINES, s_gain_code = ANALOG_GAIN;
static bool s_dump;

static double gain_of(unsigned code) { return 1024.0 / (1024.0 - code); }

static unsigned code_of(double gain)
{
    double c = 1024.0 - 1024.0 / gain;
    return c < GAIN_CODE_MIN ? GAIN_CODE_MIN : c > GAIN_CODE_MAX ? GAIN_CODE_MAX : (unsigned)c;
}

// The median of a sample of the frame's green pixels (every 97th Gr pixel), in 10-bit units
// from the high byte.
static unsigned green_median(const uint8_t *f)
{
    static uint16_t hist[256];
    memset(hist, 0, sizeof(hist));
    unsigned n = 0;
    for (size_t i = 0; i < (size_t)(WIDTH / 2) * (HEIGHT / 2); i += 97, n++) {
        size_t y = i / (WIDTH / 2) * 2, px = i % (WIDTH / 2) * 2 + 1;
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

static void capture(esp_cam_ctlr_handle_t cam, int pattern)
{
    if (!sensor_setup()) {
        return;
    }
    if (pattern == TP_OFF) {
        write16(REG_EXPOSURE, s_exposure_lines);
        write16(REG_ANALOG_GAIN, s_gain_code);
    }
    for (int i = 0; i < 2; i++) {
        memset(s_buf[i], 0xa5, FRAME_BYTES + GUARD_BYTES);
        esp_cache_msync(s_buf[i], FRAME_BYTES + GUARD_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
    s_freeze = false;
    s_after_freeze = 0;
    s_next = 0;
    s_frames = 0;
    ESP_ERROR_CHECK(write16(REG_TEST_PATTERN, pattern));
    ESP_ERROR_CHECK(esp_cam_ctlr_start(cam));
    ESP_ERROR_CHECK(write8(REG_MODE_SELECT, 1));
    // Is the sensor streaming (its frame counter, 0x0005, moves), and what has the CSI host
    // seen? The host's int_st registers clear on read.
    vTaskDelay(pdMS_TO_TICKS(300));
    uint8_t fc0 = 0, fc1 = 0, mode = 0;
    read_n(0x0005, &fc0, 1);
    read_n(REG_MODE_SELECT, &mode, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
    read_n(0x0005, &fc1, 1);
    record("  sensor: mode_select=%u frame_count %u -> %u in 500 ms", mode, fc0, fc1);
    record("  host: phy_rx=0x%08lx stopstate=0x%08lx main=0x%08lx phy_fatal=0x%08lx "
           "pkt_fatal=0x%08lx",
           (unsigned long)MIPI_CSI_HOST.phy_rx.val, (unsigned long)MIPI_CSI_HOST.phy_stopstate.val,
           (unsigned long)MIPI_CSI_HOST.int_st_main.val,
           (unsigned long)MIPI_CSI_HOST.int_st_phy_fatal.val,
           (unsigned long)MIPI_CSI_HOST.int_st_pkt_fatal.val);
    record("  host: phy=0x%08lx bndry=0x%08lx seq=0x%08lx crc=0x%08lx pld_crc=0x%08lx "
           "data_id=0x%08lx",
           (unsigned long)MIPI_CSI_HOST.int_st_phy.val,
           (unsigned long)MIPI_CSI_HOST.int_st_bndry_frame_fatal.val,
           (unsigned long)MIPI_CSI_HOST.int_st_seq_frame_fatal.val,
           (unsigned long)MIPI_CSI_HOST.int_st_crc_frame_fatal.val,
           (unsigned long)MIPI_CSI_HOST.int_st_pld_crc_fatal.val,
           (unsigned long)MIPI_CSI_HOST.int_st_data_id.val);
    record("  bridge: int_raw=0x%08lx frame_cfg=0x%08lx data_type_cfg=0x%08lx csi_en=0x%08lx",
           (unsigned long)MIPI_CSI_BRIDGE.int_raw.val, (unsigned long)MIPI_CSI_BRIDGE.frame_cfg.val,
           (unsigned long)MIPI_CSI_BRIDGE.data_type_cfg.val,
           (unsigned long)MIPI_CSI_BRIDGE.csi_en.val);
    // Let a few frames go by, then freeze A and wait for the frame being written into it.
    int64_t t0 = esp_timer_get_time();
    while (s_frames < 4 && esp_timer_get_time() - t0 < 3000000) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_freeze = true;
    bool got = xSemaphoreTake(s_a_ready, pdMS_TO_TICKS(2000)) == pdTRUE;
    write8(REG_MODE_SELECT, 0);
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_cam_ctlr_stop(cam);
    int frames = s_frames;
    double fps = frames > 1 ? (frames - 1) * 1e6 / (s_last_us - s_first_us) : 0;
    const char *name = pattern == TP_SOLID ? "solid colour" : pattern == TP_PN9 ? "PN9" : "image";
    record("RESULT test=\"%s stream\" frames=%d fps=%.2f frozen=%d", name, frames, fps, got);
    if (!got) {
        return;
    }
    const uint8_t *f = s_buf[0];
    hex_row("  row 0:", f);
    hex_row("  row 1:", f + LINE_BYTES);
    hex_row("  row 2591:", f + (size_t)(HEIGHT - 1) * LINE_BYTES);
    record("RESULT test=\"%s frame\" untouched_tail_bytes=%s guard_intact=%d", name,
           f[FRAME_BYTES - 1] == 0xa5 && f[FRAME_BYTES - 2] == 0xa5 ? "yes" : "no",
           guard_intact(f));
    if (pattern == TP_SOLID) {
        check_solid(f);
    }
    if (pattern == TP_OFF) {
        unsigned med = green_median(f);
        record("RESULT test=\"image exposure\" exposure_lines=%u exposure_ms=%.2f gain_code=%u "
               "gain=%.2f green_median=%u",
               s_exposure_lines, s_exposure_lines * 0.02629, s_gain_code, gain_of(s_gain_code), med);
        // The next frame's gain: aim the green median, black level 64, at 256.
        double signal = med > 72 ? med - 64.0 : 8.0;
        s_gain_code = code_of(gain_of(s_gain_code) * (256.0 - 64.0) / signal);
    }
    if (pattern == TP_OFF && s_dump) {
        dump_frame(f, FRAME_BYTES, 0, HEIGHT);
    }
}

void app_main(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = -1,
        .sda_io_num = CAM_SDA,
        .scl_io_num = CAM_SCL,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = IMX708_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &s_cam));

    // The console through the USB Serial/JTAG driver, with a large transmit ring: the default
    // console busy-waits on the port, which ran a frame dump at about 11 KB/s and starved the
    // idle task until the task watchdog fired.
    usb_serial_jtag_driver_config_t usj = {.tx_buffer_size = 32 * 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usj));
    usb_serial_jtag_vfs_use_driver();
    record("RESULT test=\"boot\" reset_reason=%d", (int)esp_reset_reason());
    uint8_t id[2] = {0};
    esp_err_t err = read_n(REG_CHIP_ID, id, 2);
    unsigned chip = (unsigned)id[0] << 8 | id[1];
    record("RESULT test=\"chip id\" err=%s id=0x%04x match=%d", esp_err_to_name(err), chip,
           err == ESP_OK && chip == CHIP_ID);

    bool ok = err == ESP_OK && chip == CHIP_ID;
    ESP_LOGI(TAG, "chip id 0x%04x", chip);
    if (ok) {

        esp_ldo_channel_config_t ldo_cfg = {.chan_id = MIPI_PHY_LDO_CHAN,
                                            .voltage_mv = MIPI_PHY_LDO_MV};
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
            // RAW10 lines only: the IMX708 also sends embedded data (DT 0x12), which the
            // default range 0x12-0x2f would put in the frame buffer.
            .data_type = {.bits_per_pixel = 10,
                          .data_type_min = CSI_DT_RAW10,
                          .data_type_max = CSI_DT_RAW10},
            .queue_items = 1,
            .bk_buffer_dis = 1,
        };
        esp_cam_ctlr_handle_t cam = NULL;
        err = esp_cam_new_csi_ctlr(&csi_cfg, &cam);
        record("RESULT test=\"csi controller\" err=%s", esp_err_to_name(err));
        // CSI data reaches the bridge through the ISP's input stage, which runs even with the
        // ISP bypassed, so the ISP has to exist, be clocked and know the line size. IDF
        // refuses h_res over 1920 (ISP_LL_HSIZE_MAX) even when bypassed, so it is created at
        // 1920 and the line size, in 32-bit words when bypassed, is set after.
        if (err == ESP_OK) {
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
            err = esp_isp_new_processor(&isp_cfg, &isp);
            if (err == ESP_OK) {
                // Not esp_isp_enable: IDF refuses it for a bypassed processor, which needs no
                // enabling.
                ISP.frame_cfg.hadr_num = WIDTH * 10u / 32u - 1u;
            }
            record("RESULT test=\"isp bypass\" err=%s frame_cfg=0x%08lx", esp_err_to_name(err),
                   (unsigned long)ISP.frame_cfg.val);
        }
        for (int i = 0; i < 2 && err == ESP_OK; i++) {
            // Cache-line aligned: the driver syncs the buffer with esp_cache_msync, which
            // refuses an unaligned start, and esp_cam_ctlr_alloc_buffer (IDF v6.1.1) does a
            // plain heap_caps_calloc that is not aligned.
            s_buf[i] = heap_caps_aligned_calloc(128, 1, FRAME_BYTES + GUARD_BYTES,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
            if (!s_buf[i]) {
                record("RESULT test=\"frame buffers\" failed=\"no PSRAM for buffer %d\"", i);
                err = ESP_ERR_NO_MEM;
            }
        }
        if (err == ESP_OK) {
            s_a_ready = xSemaphoreCreateBinary();
            esp_cam_ctlr_evt_cbs_t cbs = {.on_get_new_trans = on_get_new_trans,
                                          .on_trans_finished = on_trans_finished};
            ESP_ERROR_CHECK(esp_cam_ctlr_register_event_callbacks(cam, &cbs, NULL));
            ESP_ERROR_CHECK(esp_cam_ctlr_enable(cam));
            capture(cam, TP_SOLID);
            capture(cam, TP_PN9);
            // Three frames at the campods' 1 ms shutter, each setting the next one's gain, then
            // the still.
            s_exposure_lines = STILL_EXPOSURE_LINES;
            s_gain_code = GAIN_CODE_MIN;
            for (int i = 0; i < 3; i++) {
                capture(cam, TP_OFF);
            }
            s_dump = true;
            capture(cam, TP_OFF);
        }
    }

    for (unsigned n = 1;; n++) {
        printf("\n--- imx708_bench summary (done; repeat %u, every 5 s) ---\n", n);
        for (int i = 0; i < s_nlines; i++) {
            printf("%s\n", s_lines[i]);
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
