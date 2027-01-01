// The IMX708 on MIPI-CSI1, and the one frame buffer every frame arrives in. ../../p4-imx708-bench/README.md.
#pragma once

#include <atomic>
#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_cam_ctlr.h"

class Camera {
   public:
    // The shutter it starts with, 1 ms.
    static constexpr unsigned kExposureLines = 38;

    // In this order; each false if it failed, having logged why.
    bool find();          // the I2C bus, and the sensor answering with its ID
    bool set_up();        // reset, the register partition, and the controls
    bool allocate();      // the frame buffer
    bool start_receiver();

    // Frames, from here on. at_frame_end is called first thing in each frame's interrupt.
    void start(void (*at_frame_end)());
    const uint8_t *raw() const { return raw_; }

    // False if the sensor did not take it, which is counted.
    bool set_frame_lines(int lines);
    bool set_exposure(int lines);
    bool set_gain(unsigned code);
    bool paint(int level);  // every pixel, of 1023, in place of the picture; 0 for the picture

    bool streaming() const { return at_frame_end_ != nullptr; }
    int celsius();
    uint32_t i2c_errors() const { return i2c_errors_; }
    uint32_t link_errors() const { return link_errors_; }  // reported by the CSI receiver

   private:
    esp_err_t write8(uint16_t reg, uint8_t value);
    esp_err_t write16(uint16_t reg, uint16_t value);
    esp_err_t read(uint16_t reg, uint8_t *value, size_t n);
    bool write_register_partition();
    static bool on_next_buffer(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *self);
    static bool on_finished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t *t, void *self) { return false; }
    static bool on_error(esp_cam_ctlr_handle_t h, const esp_cam_ctlr_error_event_data_t *e, void *self);
    bool counted(esp_err_t err);

    i2c_master_dev_handle_t i2c_ = nullptr;
    esp_cam_ctlr_handle_t csi_ = nullptr;
    uint8_t *raw_ = nullptr;
    void (*volatile at_frame_end_)() = nullptr;  // null until frames are wanted
    std::atomic<uint32_t> i2c_errors_ = 0, link_errors_ = 0;
    int celsius_ = 0;
};
