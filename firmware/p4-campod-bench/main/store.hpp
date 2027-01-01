// The recordings' files on the card, and the task that does what would hold another one up.
//
// A recording's files are <stream id>.p4s, then <stream id>-1.p4s and on; an ID already on the card goes on from
// the next free one. Each is reserved whole beforehand, as next.p4s, and renamed when it is wanted.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "pod.hpp"

class Store {
   public:
    static constexpr size_t kFileBytes = 120u * 8 * 1024 * 1024;  // 1,006,632,960

    void start();  // once the card is mounted

    void reserve();  // the next file, in the background; does nothing if one is there or under way
    bool reserving() const { return reserving_; }
    bool ready() const { return ready_; }
    // The reserved file, as this recording's next. Returns it open, or -1.
    int take(const std::string &stream_id);

    void run(std::function<void()> job);  // in the same task, in turn
    std::vector<pod::File> list();
    bool remove(const std::string &name);
    uint32_t free_mb() const { return free_mb_; }

   private:
    void reserve_now();
    void measure_free();

    QueueHandle_t jobs_ = nullptr;
    std::atomic<bool> reserving_ = false, ready_ = false;
    std::atomic<uint32_t> free_mb_ = 0;
};
