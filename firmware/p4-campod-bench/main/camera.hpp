// The IMX708 on MIPI-CSI1, and the one frame buffer every frame arrives in. ../../p4-imx708-bench/README.md.
#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_cam_ctlr.h"

class Camera {
   public:
    // The shutter, pinned at 1 ms.
    static constexpr unsigned kExposureLines = 38;

    // In this order; each false if it failed, having logged why.
    bool find();          // the I2C bus, and the sensor answering with its ID
    bool set_up();        // reset, the register partition, and the controls
    bool allocate();      // the frame buffer
    bool start_receiver();

    // Frames, from here on. at_frame_end is called first thing in each frame's interrupt.
    void start(void (*at_frame_end)());
    const uint8_t *raw() const { return raw_; }

    esp_err_t set_frame_lines(int lines);
    esp_err_t set_gain(unsigned code);

   private:
    esp_err_t write8(uint16_t reg, uint8_t value);
    esp_err_t write16(uint16_t reg, uint16_t value);
    esp_err_t read(uint16_t reg, uint8_t *value, size_t n);
    bool write_register_partition();
    static bool on_next_buffer(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *self);
    static bool on_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *self) { return false; }

    i2c_master_dev_handle_t i2c_ = nullptr;
    esp_cam_ctlr_handle_t csi_ = nullptr;
    uint8_t *raw_ = nullptr;
    void (*volatile at_frame_end_)() = nullptr;  // null until frames are wanted
};
