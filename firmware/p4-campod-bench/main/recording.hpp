// One recording, from a start to its end: the frames that go into it, its files, and what became of each
// frame. A new recording is a new object, so nothing carries over from the last.
//
// Planes go to the card as they are encoded, and are a frame only once a commit says so. A frame's commit
// goes out in front of the next frame's first plane, in the same write, so the card has taken the whole
// frame by then and no write is added; the last one goes with the end record. A frame that is lost gets a
// commit too, saying which it was and why.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "auto_gain.hpp"
#include "camera.hpp"
#include "frame_lock.hpp"
#include "plane_encoder.hpp"
#include "pod.hpp"
#include "ring.hpp"
#include "settings.hpp"
#include "store.hpp"
#include "stream_format.hpp"

// What a recording works with.
struct Parts {
    pod::Pod &pod;
    Settings &settings;
    Camera &camera;
    FrameLock &lock;
    PlaneEncoder &encoder;
    Ring &ring;
    Store &store;
};

// For the status: this recording's, or the last one's.
struct Counts {
    std::atomic<uint32_t> first_second = 0, good = 0, overwritten = 0, never_split = 0, not_written = 0, files = 0,
                          gain_code = AutoGain::kMin, slowest_write_ms = 0;  // since last asked
    void reset();
    void fill(pod::Status *s);
};

class Recording {
   public:
    Recording(Parts &parts, Counts &counts, std::string stream_id);
    ~Recording();
    Recording(const Recording &) = delete;

    // From the frame `first` until the pod is told otherwise. Returns null then, or what failed.
    const char *run(Label first);

   private:
    // What the writer is sent.
    struct Item {
        enum Kind { kPlane, kLost, kLog, kStop } kind;
        int plane;
        uint32_t frame, jpeg_bytes;
        stream::Fate fate;  // kLost
        Label label;
        size_t before;  // bytes of commits ahead of the plane's header
        Ring::Slot slot;
    };

    // The capture side.
    void record(const Label &label);
    void lose(stream::Fate fate, uint32_t frame, const Label &label);
    void send(Item::Kind kind);
    // The writer's.
    void write_items();
    void write_plane(const Item &item);
    void write_log();
    void commit(stream::Fate fate, uint32_t frame, const Label &label, const uint32_t *bytes);
    void write(const void *data, size_t n);
    bool open_file();
    void end_file();
    void next_file();
    void reserve_when_quiet(uint32_t frame, int64_t write_us);

    Parts &p_;
    Counts &counts_;
    const std::string id_;
    const uint32_t run_id_;

    AutoGain gain_;
    uint32_t frames_ = 0;
    const char *failure_ = nullptr;

    QueueHandle_t items_;
    SemaphoreHandle_t stopped_;
    std::atomic<const char *> write_failure_ = nullptr;
    int fd_ = -1;
    size_t at_ = 0;  // bytes written to this file
    uint32_t good_here_ = 0, log_records_ = 0;
    stream::Commits commits_;
    uint32_t bytes_[4] = {};  // of the frame being written
    int64_t frame_write_us_ = 0;
    bool reserve_due_ = false, stalled_ = false;  // the next file isn't asked for; a stall since this one began
};
