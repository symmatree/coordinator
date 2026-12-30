#include "camera.hpp"

#include <cstring>
#include <vector>

#include "driver/isp.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "soc/isp_struct.h"

#include "auto_gain.hpp"
#include "geometry.hpp"
#include "log.hpp"

static constexpr gpio_num_t kSda = GPIO_NUM_7, kScl = GPIO_NUM_8;
static constexpr int kPhyLdoChannel = 3, kPhyLdoMv = 2500;
static constexpr int kLaneMbps = 900;
static constexpr uint32_t kDataTypeRaw10 = 0x2b;

static constexpr uint16_t kAddress = 0x1A;
namespace reg {
constexpr uint16_t kChipId = 0x0016, kModeSelect = 0x0100, kOrientation = 0x0101, kSoftwareReset = 0x0103,
                   kExposure = 0x0202, kAnalogGain = 0x0204, kDigitalGain = 0x020e, kFrameLength = 0x0340,
                   kTestPattern = 0x0600;
}
static constexpr uint16_t kDigitalGain1x = 0x100;

esp_err_t Camera::write8(uint16_t reg, uint8_t value)
{
    const uint8_t b[] = {(uint8_t)(reg >> 8), (uint8_t)reg, value};
    return i2c_master_transmit(i2c_, b, sizeof(b), 100);
}

esp_err_t Camera::write16(uint16_t reg, uint16_t value)
{
    const uint8_t b[] = {(uint8_t)(reg >> 8), (uint8_t)reg, (uint8_t)(value >> 8), (uint8_t)value};
    return i2c_master_transmit(i2c_, b, sizeof(b), 100);
}

esp_err_t Camera::read(uint16_t reg, uint8_t *value, size_t n)
{
    const uint8_t r[] = {(uint8_t)(reg >> 8), (uint8_t)reg};
    return i2c_master_transmit_receive(i2c_, r, sizeof(r), value, n, 100);
}

esp_err_t Camera::set_frame_lines(int lines) { return write16(reg::kFrameLength, (uint16_t)lines); }
esp_err_t Camera::set_gain(unsigned code) { return write16(reg::kAnalogGain, (uint16_t)code); }

bool Camera::find()
{
    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port = -1;
    bus_cfg.sda_io_num = kSda;
    bus_cfg.scl_io_num = kScl;
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus = nullptr;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    i2c_device_config_t dev_cfg = {};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address = kAddress;
    dev_cfg.scl_speed_hz = 400000;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &i2c_));
    uint8_t id[2] = {};
    bool ok = read(reg::kChipId, id, 2) == ESP_OK && (id[0] << 8 | id[1]) == 0x0708;
    g_log.result("RESULT test=\"camera\" chip_id=0x%02x%02x", id[0], id[1]);
    return ok;
}

// The regs partition: ../../p4-imx708-bench/README.md, "The register partition".
struct __attribute__((packed)) RegsHeader {
    char magic[8];
    uint32_t version, count, crc;
    char source[64];
};

struct __attribute__((packed)) RegsRecord {
    uint16_t addr;
    uint8_t value, op;
    uint16_t arg, zero;
};

bool Camera::write_register_partition()
{
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x41, "regs");
    RegsHeader h;
    if (!part || esp_partition_read(part, 0, &h, sizeof(h)) != ESP_OK || memcmp(h.magic, "P4IMXREG", 8) != 0 ||
        h.version != 1 || sizeof(h) + h.count * sizeof(RegsRecord) > part->size) {
        g_log.result("RESULT test=\"registers\" failed=\"no register image in the regs partition\"");
        return false;
    }
    std::vector<RegsRecord> recs(h.count);
    size_t n = h.count * sizeof(RegsRecord);
    if (esp_partition_read(part, sizeof(h), recs.data(), n) != ESP_OK) {
        g_log.result("RESULT test=\"registers\" failed=\"read\"");
        return false;
    }
    // zlib's CRC-32 is the ROM's little-endian CRC-32 with the usual pre- and post-inversion.
    uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)recs.data(), n);
    if (crc != h.crc) {
        g_log.result("RESULT test=\"registers\" failed=\"crc 0x%08lx, header says 0x%08lx\"", (unsigned long)crc,
                     (unsigned long)h.crc);
        return false;
    }
    unsigned written = 0, skipped = 0;
    esp_err_t err = ESP_OK;
    for (uint32_t i = 0; i < h.count && err == ESP_OK; i++) {
        const RegsRecord &r = recs[i];
        if (r.op == 0) {
            err = write8(r.addr, r.value);
            written++;
        } else if (r.op == 1) {
            uint8_t v = 0;
            err = read(r.addr, &v, 1);
            if (err == ESP_OK && v != r.value) {
                i += r.arg;
                skipped += r.arg;
            }
        } else {
            err = ESP_ERR_INVALID_ARG;
        }
    }
    g_log.result("RESULT test=\"registers\" source=\"%.64s\" records=%lu written=%u skipped=%u err=%s", h.source,
                 (unsigned long)h.count, written, skipped, esp_err_to_name(err));
    return err == ESP_OK;
}

// Software reset, as the module's power and reset are not wired to the P4; the Pi driver's
// full-resolution mode, from the register partition; then the controls, with the frame length stretched
// to one second.
bool Camera::set_up()
{
    if (write8(reg::kSoftwareReset, 1) != ESP_OK) {
        g_log.result("RESULT test=\"sensor\" failed=\"software reset\"");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    if (write8(reg::kModeSelect, 0) != ESP_OK || !write_register_partition()) {
        return false;
    }
    return set_frame_lines(kFrameLines1s) == ESP_OK && write16(reg::kExposure, kExposureLines) == ESP_OK &&
           set_gain(AutoGain::kMin) == ESP_OK && write16(reg::kDigitalGain, kDigitalGain1x) == ESP_OK &&
           write8(reg::kOrientation, 0) == ESP_OK && write16(reg::kTestPattern, 0) == ESP_OK;
}

bool Camera::allocate()
{
    raw_ = (uint8_t *)heap_caps_aligned_calloc(128, 1, kFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    ended_ = xSemaphoreCreateCounting(64, 0);
    return raw_ && ended_;
}

bool Camera::on_next_buffer(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *self)
{
    Camera *c = (Camera *)self;
    if (auto f = c->at_frame_end_) {  // esp_cam_ctlr_start calls this once too
        f();
    }
    t->buffer = c->raw_;
    t->buflen = kFrameBytes;
    return false;
}

bool Camera::on_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *self)
{
    Camera *c = (Camera *)self;
    c->end_us_ = esp_timer_get_time();
    c->frames_ = c->frames_ + 1;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(c->ended_, &woken);
    return woken == pdTRUE;
}

bool Camera::start_receiver()
{
    esp_ldo_channel_config_t ldo_cfg = {};
    ldo_cfg.chan_id = kPhyLdoChannel;
    ldo_cfg.voltage_mv = kPhyLdoMv;
    esp_ldo_channel_handle_t ldo = nullptr;
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo_cfg, &ldo));
    esp_cam_ctlr_csi_config_t csi_cfg = {};
    csi_cfg.ctlr_id = 0;
    csi_cfg.h_res = kWidth;
    csi_cfg.v_res = kHeight;
    csi_cfg.data_lane_num = 2;
    csi_cfg.lane_bit_rate_mbps = kLaneMbps;
    csi_cfg.input_data_color_type = CAM_CTLR_COLOR_RAW10;
    csi_cfg.output_data_color_type = CAM_CTLR_COLOR_RAW10;
    csi_cfg.data_type.bits_per_pixel = 10;
    csi_cfg.data_type.data_type_min = kDataTypeRaw10;
    csi_cfg.data_type.data_type_max = kDataTypeRaw10;
    csi_cfg.queue_items = 1;
    csi_cfg.bk_buffer_dis = 1;
    if (esp_cam_new_csi_ctlr(&csi_cfg, &csi_) != ESP_OK) {
        g_log.result("RESULT test=\"camera\" failed=\"csi controller\"");
        return false;
    }
    // The ISP has to exist, bypassed, with its line size in 32-bit words:
    // ../../p4-imx708-bench/README.md.
    esp_isp_processor_cfg_t isp_cfg = {};
    isp_cfg.clk_hz = 80 * 1000 * 1000;
    isp_cfg.input_data_source = ISP_INPUT_DATA_SOURCE_CSI;
    isp_cfg.input_data_color_type = ISP_COLOR_RAW10;
    isp_cfg.output_data_color_type = ISP_COLOR_RAW10;
    isp_cfg.h_res = 1920;
    isp_cfg.v_res = kHeight;
    isp_cfg.flags.bypass_isp = 1;
    isp_proc_handle_t isp = nullptr;
    if (esp_isp_new_processor(&isp_cfg, &isp) != ESP_OK) {
        g_log.result("RESULT test=\"camera\" failed=\"isp\"");
        return false;
    }
    ISP.frame_cfg.hadr_num = kWidth * 10u / 32u - 1u;
    esp_cam_ctlr_evt_cbs_t cbs = {};
    cbs.on_get_new_trans = on_next_buffer;
    cbs.on_trans_finished = on_finished;
    ESP_ERROR_CHECK(esp_cam_ctlr_register_event_callbacks(csi_, &cbs, this));
    ESP_ERROR_CHECK(esp_cam_ctlr_enable(csi_));
    return true;
}

void Camera::start(void (*at_frame_end)())
{
    ESP_ERROR_CHECK(esp_cam_ctlr_start(csi_));
    at_frame_end_ = at_frame_end;
    ESP_ERROR_CHECK(write8(reg::kModeSelect, 1));
}

void Camera::stop()
{
    write8(reg::kModeSelect, 0);
    vTaskDelay(pdMS_TO_TICKS(1200));  // the frame under way
    esp_cam_ctlr_stop(csi_);
}

std::optional<Camera::Frame> Camera::wait(uint32_t timeout_ms)
{
    if (xSemaphoreTake(ended_, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return std::nullopt;
    }
    int missed = 0;
    while (xSemaphoreTake(ended_, 0) == pdTRUE) {
        missed++;
    }
    return Frame{.end_us = end_us_, .number = frames_, .missed = missed};
}
