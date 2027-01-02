// The recordings' files on the card.
//
// A recording's files are <stream id>.p4s, then <stream id>-1.p4s and on; an ID already on the card goes on from
// the next free one. Each is reserved whole beforehand, as next.p4s, by a task below the writer, and renamed when
// it is wanted.
#pragma once

#include <atomic>
#include <cstddef>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class Store {
   public:
    static constexpr size_t kFileBytes = 120u * 8 * 1024 * 1024;  // 1,006,632,960: README.md, "Reserving the files"

    void start();  // once the card is mounted; reserves the first

    void reserve();  // the next file, in the background; does nothing if one is there or under way
    bool reserving() const { return reserving_; }
    bool ready() const { return ready_; }
    // The reserved file, as this recording's next. Returns it open, or -1.
    int take(const std::string &stream_id);

   private:
    void reserve_now();

    SemaphoreHandle_t wanted_ = nullptr;
    std::atomic<bool> reserving_ = false, ready_ = false;
};
