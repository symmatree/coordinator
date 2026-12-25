// The IMX708's frame timing against the PPS, camera only: no split, no JPEG, no card.
//
// The sensor runs free at a frame length of one second. The PPS and the frame ends are stamped
// on one counter, the MCPWM capture timer: the PPS edge latches it in hardware, and a frame end
// latches it by software from the CSI DMA's interrupt. Each stamp is printed as it happens and
// analyze.py does the arithmetic. README.md has the line formats.
//
// The sensor and CSI setup is ../p4-imx708-bench's; its README has what each step is for.

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/isp.h"
#include "driver/mcpwm_cap.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/mcpwm_ll.h"
#include "soc/isp_struct.h"

#define PPS_GPIO GPIO_NUM_21
#define CAM_SDA 7
#define CAM_SCL 8
#define MIPI_PHY_LDO_CHAN 3
#define MIPI_PHY_LDO_MV 2500

#define IMX708_ADDR 0x1A
#define REG_CHIP_ID 0x0016
#define CHIP_ID 0x0708
#define REG_MODE_SELECT 0x0100
#define REG_ORIENTATION 0x0101
#define REG_SW_RESET 0x0103
#define REG_TEMPERATURE 0x013a
#define REG_EXPOSURE 0x0202
#define REG_ANALOG_GAIN 0x0204
#define REG_DIGITAL_GAIN 0x020e
#define REG_FRAME_LENGTH 0x0340
#define REG_TEST_PATTERN 0x0600
#define WIDTH 4608u
#define HEIGHT 2592u
#define FRAME_BYTES (WIDTH * 10u / 8u * HEIGHT)
#define LANE_MBPS 900
#define CSI_DT_RAW10 0x2b

// A line is 15648 pixel clocks at 595.2 MHz, 26.29 us, so a second is 38,037 lines.
#define FRAME_LINES_1S 38037u
#define EXPOSURE_LINES 38u  // 1 ms, as the campods run
#define ANALOG_GAIN 112u
#define DIGITAL_GAIN 0x100u

// The frame-length steps: 100 lines (2.6 ms) up, then back, first written straight after a frame
// end and then half a second later, the four of them twice.
#define STEP_LINES 100u
#define STEP_FIRST_FRAME 60u
#define STEP_EVERY 20u
#define STEPS 8u
#define STEP_LATE_MS 500u

// Capture channels, numbered by the driver in the order they are made.
enum { CH_PPS, CH_FRAME, CH_DONE, CHANNELS };

typedef struct {
    uint8_t ch;
    uint32_t count;
} stamp_t;

static QueueHandle_t s_q;
static volatile bool s_streaming;
static volatile uint32_t s_lost;
static uint8_t *s_raw;
static i2c_master_dev_handle_t s_cam;

static bool IRAM_ATTR on_cap(mcpwm_cap_channel_handle_t h, const mcpwm_capture_event_data_t *e, void *u)
{
    stamp_t s = {.ch = (uint8_t)(uintptr_t)u, .count = e->cap_value};
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(s_q, &s, &woken) != pdTRUE) {
        s_lost++;
    }
    return woken == pdTRUE;
}

// The CSI driver's DMA-done interrupt calls this first, then cache-syncs the frame buffer, then
// calls on_trans_finished. It is also called once from esp_cam_ctlr_start.
static bool IRAM_ATTR on_get_new_trans(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *u)
{
    if (s_streaming) {
        mcpwm_ll_trigger_soft_capture(MCPWM_LL_GET_HW(0), CH_FRAME);
    }
    t->buffer = s_raw;
    t->buflen = FRAME_BYTES;
    return false;
}

static bool IRAM_ATTR on_trans_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *u)
{
    mcpwm_ll_trigger_soft_capture(MCPWM_LL_GET_HW(0), CH_DONE);
    return false;
}

static void capture_timer_start(void)
{
    s_q = xQueueCreate(64, sizeof(stamp_t));
    mcpwm_cap_timer_handle_t timer = NULL;
    mcpwm_capture_timer_config_t tcfg = {.group_id = 0, .clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT};
    ESP_ERROR_CHECK(mcpwm_new_capture_timer(&tcfg, &timer));
    for (int i = 0; i < CHANNELS; i++) {
        mcpwm_capture_channel_config_t ccfg = {
            .gpio_num = i == CH_PPS ? PPS_GPIO : -1,
            .prescale = 1,
            .flags.neg_edge = i == CH_PPS,
        };
        mcpwm_cap_channel_handle_t ch = NULL;
        ESP_ERROR_CHECK(mcpwm_new_capture_channel(timer, &ccfg, &ch));
        mcpwm_capture_event_callbacks_t cbs = {.on_cap = on_cap};
        ESP_ERROR_CHECK(mcpwm_capture_channel_register_event_callbacks(ch, &cbs, (void *)(uintptr_t)i));
        ESP_ERROR_CHECK(mcpwm_capture_channel_enable(ch));
    }
    ESP_ERROR_CHECK(gpio_pulldown_en(PPS_GPIO));
    ESP_ERROR_CHECK(mcpwm_capture_timer_enable(timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_start(timer));
    uint32_t hz = 0;
    ESP_ERROR_CHECK(mcpwm_capture_timer_get_resolution(timer, &hz));
    printf("HZ %" PRIu32 "\n", hz);
}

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

// The regs partition: ../p4-imx708-bench/README.md, "The register partition".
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

static esp_err_t write_reg_partition(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x41, "regs");
    regs_header_t h;
    if (!part || esp_partition_read(part, 0, &h, sizeof(h)) != ESP_OK ||
        memcmp(h.magic, "P4IMXREG", 8) != 0 || h.version != 1 ||
        sizeof(h) + h.count * sizeof(regs_record_t) > part->size) {
        printf("no register image in the regs partition\n");
        return ESP_ERR_NOT_FOUND;
    }
    size_t n = h.count * sizeof(regs_record_t);
    regs_record_t *recs = malloc(n);
    ESP_ERROR_CHECK(recs ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_partition_read(part, sizeof(h), recs, n));
    esp_err_t err = esp_rom_crc32_le(0, (const uint8_t *)recs, n) == h.crc ? ESP_OK : ESP_ERR_INVALID_CRC;
    for (uint32_t i = 0; i < h.count && err == ESP_OK; i++) {
        const regs_record_t *r = &recs[i];
        if (r->op == 0) {
            err = write8(r->addr, r->value);
        } else if (r->op == 1) {
            uint8_t v = 0;
            err = read_n(r->addr, &v, 1);
            if (err == ESP_OK && v != r->value) {
                i += r->arg;
            }
        } else {
            err = ESP_ERR_INVALID_ARG;
        }
    }
    free(recs);
    return err;
}

static void sensor_setup(void)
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
    uint8_t id[2] = {0};
    ESP_ERROR_CHECK(read_n(REG_CHIP_ID, id, 2));
    printf("chip id 0x%02x%02x\n", id[0], id[1]);
    ESP_ERROR_CHECK((id[0] << 8 | id[1]) == CHIP_ID ? ESP_OK : ESP_ERR_NOT_FOUND);

    ESP_ERROR_CHECK(write8(REG_SW_RESET, 1));
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_ERROR_CHECK(write8(REG_MODE_SELECT, 0));
    ESP_ERROR_CHECK(write_reg_partition());
    ESP_ERROR_CHECK(write16(REG_FRAME_LENGTH, FRAME_LINES_1S));
    ESP_ERROR_CHECK(write16(REG_EXPOSURE, EXPOSURE_LINES));
    ESP_ERROR_CHECK(write16(REG_ANALOG_GAIN, ANALOG_GAIN));
    ESP_ERROR_CHECK(write16(REG_DIGITAL_GAIN, DIGITAL_GAIN));
    ESP_ERROR_CHECK(write8(REG_ORIENTATION, 0));
    ESP_ERROR_CHECK(write16(REG_TEST_PATTERN, 0));
}

static void camera_start(void)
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
    ESP_ERROR_CHECK(esp_cam_new_csi_ctlr(&csi_cfg, &cam));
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
    ESP_ERROR_CHECK(esp_isp_new_processor(&isp_cfg, &isp));
    ISP.frame_cfg.hadr_num = WIDTH * 10u / 32u - 1u;

    s_raw = heap_caps_aligned_calloc(128, 1, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    ESP_ERROR_CHECK(s_raw ? ESP_OK : ESP_ERR_NO_MEM);
    esp_cam_ctlr_evt_cbs_t cbs = {.on_get_new_trans = on_get_new_trans,
                                  .on_trans_finished = on_trans_finished};
    ESP_ERROR_CHECK(esp_cam_ctlr_register_event_callbacks(cam, &cbs, NULL));
    ESP_ERROR_CHECK(esp_cam_ctlr_enable(cam));
    ESP_ERROR_CHECK(esp_cam_ctlr_start(cam));
    s_streaming = true;
    ESP_ERROR_CHECK(write8(REG_MODE_SELECT, 1));
}

void app_main(void)
{
    printf("pps_bench: reset_reason=%d\n", (int)esp_reset_reason());
    capture_timer_start();
    sensor_setup();
    printf("LINES %u\n", FRAME_LINES_1S);
    camera_start();

    uint32_t frame = 0, lost = 0;
    for (;;) {
        stamp_t s;
        xQueueReceive(s_q, &s, portMAX_DELAY);
        if (s.ch == CH_PPS) {
            printf("P %" PRIu32 "\n", s.count);
        } else if (s.ch == CH_DONE) {
            printf("D %" PRIu32 "\n", s.count);
        } else {
            frame++;
            uint32_t since = frame - STEP_FIRST_FRAME, step = since / STEP_EVERY;
            if (frame >= STEP_FIRST_FRAME && since % STEP_EVERY == 0 && step < STEPS) {
                unsigned late = step / 2 % 2 ? STEP_LATE_MS : 0;
                unsigned lines = FRAME_LINES_1S + (step % 2 ? 0 : STEP_LINES);
                vTaskDelay(pdMS_TO_TICKS(late));
                ESP_ERROR_CHECK(write16(REG_FRAME_LENGTH, lines));
                printf("W %" PRIu32 " %u %u\n", frame, lines, late);
            }
            printf("F %" PRIu32 " %" PRIu32 "\n", frame, s.count);
            if (frame % 10 == 0) {
                uint8_t t = 0;
                if (read_n(REG_TEMPERATURE, &t, 1) == ESP_OK) {
                    printf("T %" PRIu32 " %d\n", frame, (int8_t)t);
                }
            }
        }
        if (s_lost != lost) {
            lost = s_lost;
            printf("LOST %" PRIu32 "\n", lost);
        }
    }
}
