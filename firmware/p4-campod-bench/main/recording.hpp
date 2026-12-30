// One recording: a file reserved on the card, the frames that go into it, and what they took. A new
// recording is a new object, so nothing carries over from the last.
#pragma once

#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "auto_gain.hpp"
#include "camera.hpp"
#include "card.hpp"
#include "plane_encoder.hpp"
#include "ring.hpp"

class Recording {
   public:
    static constexpr const char *kPath = RECORDINGS "/run.p4s";
    static constexpr int kFrames = 120;

    Recording(Camera &camera, PlaneEncoder &encoder, Ring &ring) : camera_(camera), encoder_(encoder), ring_(ring) {}
    Recording(const Recording &) = delete;

    bool open();   // deletes the last run and reserves the file
    void begin();  // starts the writer, with the log so far as the first record
    void run();    // records kFrames, or fewer if something fails
    void end();    // writes out what is left, and the end record
    void read_back() const;  // from the card, as the server and split_stream.py will
    void log_result() const;

   private:
    // What the writer is sent.
    struct Item {
        enum Kind { kPlane, kLog, kStop } kind;
        int frame, plane;
        uint32_t jpeg_bytes;
        Ring::Slot slot;
    };
    struct Total {
        int64_t sum = 0, worst = 0;
        void add(int64_t us)
        {
            sum += us;
            worst = us > worst ? us : worst;
        }
    };

    // The capture side.
    void record(const Camera::Frame &frame);
    void flush_log();
    // The writer's.
    void write_items();
    void write_plane(const Item &item);
    void write_log();
    void write(const void *data, size_t n);

    Camera &camera_;
    PlaneEncoder &encoder_;
    Ring &ring_;
    AutoGain gain_;

    int64_t began_us_ = 0, last_flush_us_ = 0;
    int64_t first_end_us_ = 0, last_end_us_ = 0;
    int frames_ = 0, dropped_ = 0, overrun_ = 0, last_number_ = 0;
    unsigned median_sum_ = 0, split_wrong_ = 0;
    Total compute_, split_, late_start_;
    int64_t ring_wait_us_ = 0;
    const char *failure_ = nullptr;

    int fd_ = -1;
    QueueHandle_t items_ = nullptr;
    SemaphoreHandle_t written_all_ = nullptr;
    uint32_t log_records_ = 0;
    int written_ = 0;
    Total write_;
    int64_t frame_write_us_ = 0;
    uint64_t jpeg_bytes_ = 0;
    const char *volatile write_failure_ = nullptr;
};
