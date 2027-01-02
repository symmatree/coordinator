// Records what the pod is told to, as soon as it can.
#pragma once

#include <mutex>
#include <string>

#include "recording.hpp"

class Recorder {
   public:
    explicit Recorder(Parts parts) : p_(parts) {}
    [[noreturn]] void run();

    // From any task. Empty: don't record. Said again, it changes nothing.
    void record_as(std::string_view stream_id);
    uint16_t heartbeat() const { return flags_; }  // Heartbeat's recording and saved

   private:
    std::string wanted() const;
    void try_to_record(const std::string &stream_id);
    void wait_for(const char *what, int ms);

    Parts p_;
    std::atomic<uint16_t> flags_ = 0;
    const char *waiting_for_ = nullptr;
    mutable std::mutex mutex_;  // over the next
    std::string wanted_;
};
