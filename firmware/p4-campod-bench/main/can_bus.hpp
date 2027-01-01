// pod::CanNode on the P4's CAN controller, in a task of its own: started before the card or the camera, so
// that a pod whose capture side fails is still on the bus. README.md, "On the bus".
#pragma once

#include <atomic>
#include <functional>

#include "can_node.hpp"
#include "esp_twai.h"
#include "firmware.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

class CanBus final : private pod::CanPort {
   public:
    // pulse: esp_timer at the last PPS edge, or 0. background: runs a job in another task.
    CanBus(pod::Pod &pod, Firmware &firmware, std::function<uint64_t()> pulse,
           std::function<void(std::function<void()>)> background)
        : pod_(pod), firmware_(firmware), pulse_(std::move(pulse)), background_(std::move(background))
    {
    }
    void start();
    uint32_t errors() const { return errors_ + lost_; }

   private:
    struct Frame {
        uint32_t id;
        uint8_t len, data[8];
        int64_t at_us;
    };

    bool send(uint32_t id, const uint8_t *data, uint8_t len) override;
    uint64_t now_us() override;
    uint64_t last_pulse_us() override { return pulse_(); }
    void run(std::function<void()> job) override { background_(std::move(job)); }

    void run_task();
    static bool on_receive(twai_node_handle_t h, const twai_rx_done_event_data_t *e, void *self);
    static bool on_error(twai_node_handle_t h, const twai_error_event_data_t *e, void *self);

    pod::Pod &pod_;
    Firmware &firmware_;
    std::function<uint64_t()> pulse_;
    std::function<void(std::function<void()>)> background_;
    twai_node_handle_t twai_ = nullptr;
    QueueHandle_t received_ = nullptr;
    std::atomic<uint32_t> errors_ = 0, lost_ = 0;
};
