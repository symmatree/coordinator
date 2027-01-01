#include "recording.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstring>

#include "esp_cache.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/task.h"

#include "geometry.hpp"
#include "log.hpp"

static constexpr int64_t kLogEveryUs = 5000000;      // at most
static constexpr size_t kLogRecord = 16384;          // the most text in one
static constexpr size_t kSpare = 16 * 1024 * 1024;   // less than this left and a frame may not fit: the next file
static constexpr int64_t kStallUs = 1000000;

void Counts::reset()
{
    for (auto *n : {&first_second, &good, &overwritten, &never_split, &not_written, &files, &slowest_write_ms}) {
        *n = 0;
    }
}

void Counts::fill(pod::Status *s)
{
    s->first_second = first_second;
    s->good = good;
    s->overwritten = overwritten;
    s->never_split = never_split;
    s->not_written = not_written;
    s->files = files;
    s->gain_code = gain_code;
    s->slowest_write_ms = slowest_write_ms.exchange(0);
}

Recording::Recording(Parts &parts, Counts &counts, std::string id)
    : p_(parts), counts_(counts), id_(std::move(id)), run_id_(esp_random() | 1),
      items_(xQueueCreate(16, sizeof(Item))), stopped_(xSemaphoreCreateBinary())
{
    counts_.reset();
}

Recording::~Recording()
{
    vQueueDelete(items_);
    vSemaphoreDelete(stopped_);
}

const char *Recording::run(Label label)
{
    if (!open_file()) {
        return "no file";
    }
    counts_.first_second = label.second;
    const uint8_t *board = p_.pod.identity().board_id;
    g_log.event("start stream=%s run_id=%08lx board=%02x%02x%02x%02x%02x%02x image=%016llx second=%lu", id_.c_str(),
                (unsigned long)run_id_, board[0], board[1], board[2], board[3], board[4], board[5],
                (unsigned long long)p_.pod.identity().image_id, (unsigned long)label.second);
    for (const pod::Setting *s : p_.pod.settings()) {
        g_log.line("setting %s=%ld", s->name, (long)*s);
    }
    xTaskCreatePinnedToCore(
        [](void *self) {
            ((Recording *)self)->write_items();
            vTaskDelete(nullptr);
        },
        "sd_writer", 6144, this, 5, nullptr, 1);
    send(Item::kLog);

    int64_t flushed = esp_timer_get_time();
    for (record(label); !failure_ && !write_failure_ && p_.pod.to_record() == id_;) {
        auto next = p_.lock.next(3000);
        if (!next) {
            failure_ = "no frame within 3 s";
            break;
        }
        // Frames that ended while the last one was being handled are lost, and said to be.
        while (auto newer = p_.lock.next(0)) {
            lose(stream::kNeverSplit, stream::kNoFrame, *next);
            next = newer;
        }
        record(*next);
        if (esp_timer_get_time() - flushed >= kLogEveryUs) {
            send(Item::kLog);
            flushed = esp_timer_get_time();
        }
    }
    const char *failure = failure_ ? failure_ : write_failure_.load();
    g_log.line("stop failure=%s", failure ? failure : "none");
    send(Item::kLog);
    send(Item::kStop);
    xSemaphoreTake(stopped_, portMAX_DELAY);
    failure = failure ? failure : write_failure_.load();
    g_log.event("stopped stream=%s files=%lu good=%lu overwritten=%lu never_split=%lu not_written=%lu failure=%s",
                id_.c_str(), (unsigned long)counts_.files, (unsigned long)counts_.good,
                (unsigned long)counts_.overwritten, (unsigned long)counts_.never_split,
                (unsigned long)counts_.not_written, failure ? failure : "none");
    if (reserve_due_) {
        p_.store.reserve();
    }
    return failure;
}

// Split and encode the frame's four planes, and push them to the writer. The split has to be done before
// the next frame starts arriving over this one.
void Recording::record(const Label &label)
{
    const int64_t t0 = esp_timer_get_time();
    const uint8_t *raw = p_.camera.raw();
    int64_t ring_wait = 0, split_done = 0;
    uint32_t bytes[kPlanes] = {};
    bool overwritten = false;
    unsigned wrong = 0;
    for (unsigned p = 0; p < kPlanes; p++) {
        p_.encoder.split(raw, p);
        split_done = esp_timer_get_time();
        if (split_done - label.end_us > label.window_us) {
            overwritten = true;  // what was split is not to be used
            lose(stream::kOverwritten, frames_, label);
            break;
        }
        if (frames_ == 0) {
            wrong += p_.encoder.check(raw, p);
        }
        Item item = {};
        item.kind = Item::kPlane;
        item.plane = (int)p;
        item.frame = frames_;
        item.label = label;
        item.before = p == 0 ? stream::kSector : 0;
        item.slot = p_.ring.reserve(&ring_wait);
        uint8_t *header = p_.ring.at(item.slot) + item.before;
        if (!p_.encoder.encode(p_.settings.jpeg_quality, header + stream::kHeader,
                               item.slot.room - item.before - stream::kHeader, &bytes[p])) {
            failure_ = "encode";
            lose(stream::kNotWritten, frames_, label);
            break;
        }
        // Padded, the record carries whatever the ring held after the JPEG, which a decoder ignores.
        bytes[p] = item.jpeg_bytes = std::max(bytes[p], (uint32_t)(int32_t)p_.settings.test_plane_bytes);
        stream::write_plane_header(header, run_id_, frames_, p, item.jpeg_bytes, label);
        esp_cache_msync(header, stream::kHeader, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        p_.ring.push(item.slot, item.before + stream::record_bytes(item.jpeg_bytes));
        xQueueSend(items_, &item, portMAX_DELAY);
    }

    // Gain for a later frame, from this one, while the buffer still holds it. The CPU reads it
    // through the cache, so the DMA'd frame is synced first.
    if (const int32_t fixed = p_.settings.gain_code) {
        gain_.fix(fixed);
        p_.camera.set_gain(gain_.code());
    } else if (!overwritten) {
        esp_cache_msync((void *)raw, kFrameBytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        p_.camera.set_gain(gain_.update(raw));
    }
    counts_.gain_code = gain_.code();

    g_log.line("frame %lu sensor_frame=%lu end_us=%lld split_done_ms=%.1f compute_ms=%.1f ring_wait_ms=%.1f "
               "gain_code=%u green_median=%u planes=%lu,%lu,%lu,%lu dropped=%lu overrun=%lu split_wrong=%u",
               (unsigned long)frames_, (unsigned long)label.sensor_frame, (long long)label.end_us,
               (split_done - label.end_us) / 1000.0, (esp_timer_get_time() - t0 - ring_wait) / 1000.0,
               ring_wait / 1000.0, gain_.code(), gain_.green_median(), (unsigned long)bytes[0],
               (unsigned long)bytes[1], (unsigned long)bytes[2], (unsigned long)bytes[3],
               (unsigned long)counts_.never_split, (unsigned long)(counts_.overwritten + overwritten), wrong);
    frames_++;
}

void Recording::lose(stream::Fate fate, uint32_t frame, const Label &label)
{
    Item item = {};
    item.kind = Item::kLost;
    item.fate = fate;
    item.frame = frame;
    item.label = label;
    xQueueSend(items_, &item, portMAX_DELAY);
}

void Recording::send(Item::Kind kind)
{
    Item item = {};
    item.kind = kind;
    xQueueSend(items_, &item, portMAX_DELAY);
}

// ---- The writer, in a task of its own on the other core.

void Recording::write_items()
{
    for (;;) {
        Item item;
        xQueueReceive(items_, &item, portMAX_DELAY);
        switch (item.kind) {
        case Item::kPlane: write_plane(item); break;
        case Item::kLost:
            commit(item.fate, item.frame, item.label, nullptr);
            frame_write_us_ = 0;
            break;
        case Item::kLog: write_log(); break;
        case Item::kStop:
            end_file();
            xSemaphoreGive(stopped_);
            return;
        }
    }
}

// After a failure nothing more is written.
void Recording::write(const void *data, size_t n)
{
    if (!write_failure_ && ::write(fd_, data, n) != (ssize_t)n) {
        write_failure_ = "write";
    }
    at_ += n;
}

void Recording::commit(stream::Fate fate, uint32_t frame, const Label &label, const uint32_t *bytes)
{
    if (!commits_.add(fate, frame, label, bytes)) {
        write_failure_ = "more commits than there is room for";
    }
    switch (fate) {
    case stream::kGood:
        counts_.good++;
        good_here_++;
        break;
    case stream::kOverwritten: counts_.overwritten++; break;
    case stream::kNeverSplit: counts_.never_split++; break;
    case stream::kNotWritten: counts_.not_written++; break;
    }
}

void Recording::write_plane(const Item &item)
{
    if (item.plane == 0 && at_ > Store::kFileBytes - kSpare) {
        next_file();
    }
    const int64_t t0 = esp_timer_get_time();
    uint8_t *data = p_.ring.at(item.slot);
    if (item.before) {
        commits_.take(data, run_id_);
        esp_cache_msync(data, item.before, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
    write(data, item.before + stream::record_bytes(item.jpeg_bytes));
    p_.ring.free(item.slot);
    bytes_[item.plane] = item.jpeg_bytes;
    frame_write_us_ += esp_timer_get_time() - t0;
    if (item.plane < (int)kPlanes - 1) {
        return;
    }
    commit(write_failure_ ? stream::kNotWritten : stream::kGood, item.frame, item.label, bytes_);
    g_log.line("written frame=%lu write_ms=%.1f ring_mb=%.2f reserving=%d", (unsigned long)item.frame,
               frame_write_us_ / 1000.0, p_.ring.used() / 1e6, p_.store.reserving());
    counts_.slowest_write_ms = std::max<uint32_t>(counts_.slowest_write_ms, frame_write_us_ / 1000);
    reserve_when_quiet(item.frame, frame_write_us_);
    frame_write_us_ = 0;
}

// Everything the log has waiting, as many records as that takes.
void Recording::write_log()
{
    static uint8_t buf[stream::record_bytes(kLogRecord)] __attribute__((aligned(128)));
    while (const size_t text = g_log.buffer().take((char *)buf + stream::kHeader, kLogRecord)) {
        const size_t n = stream::record_bytes(text);
        stream::write_log_header(buf, run_id_, log_records_++, text);
        memset(buf + stream::kHeader + text, 0, n - stream::kHeader - text);
        write(buf, n);
    }
}

// ---- Its files.

bool Recording::open_file()
{
    fd_ = p_.store.take(id_);
    at_ = 0;
    good_here_ = 0;
    reserve_due_ = true;
    stalled_ = false;
    counts_.files++;
    return fd_ >= 0;
}

// What is left to commit, then the end record, in one write.
void Recording::end_file()
{
    static uint8_t tail[(stream::Commits::kMostSectors + 1) * stream::kSector] __attribute__((aligned(128)));
    size_t n = 0;
    for (; !commits_.empty(); n += stream::kSector) {
        commits_.take(tail + n, run_id_);
    }
    stream::write_end_record(tail + n, good_here_);
    write(tail, n + stream::kSector);
    fsync(fd_);
    close(fd_);
    fd_ = -1;
}

void Recording::next_file()
{
    const int64_t t0 = esp_timer_get_time();
    end_file();
    const int64_t t1 = esp_timer_get_time();
    while (p_.store.reserving()) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    const int64_t t2 = esp_timer_get_time();
    if (!open_file()) {
        write_failure_ = "no room for the next file";
    }
    g_log.event("rollover to_file=%lu close_ms=%.1f wait_reserved_ms=%.1f open_ms=%.1f ring_mb=%.2f",
                (unsigned long)counts_.files, (t1 - t0) / 1000.0, (t2 - t1) / 1000.0,
                (esp_timer_get_time() - t2) / 1000.0, p_.ring.used() / 1e6);
}

// The next file is reserved once the card has stalled and the writer has caught up, so as not to meet the
// next stall, or from halfway through this file if it hasn't stalled by then
// (../../p4-bench/experiments.md, topic 3).
void Recording::reserve_when_quiet(uint32_t frame, int64_t write_us)
{
    stalled_ = stalled_ || write_us > kStallUs;
    if (reserve_due_ && ((stalled_ && p_.ring.used() == 0) || at_ > Store::kFileBytes / 2)) {
        reserve_due_ = false;
        g_log.line("reserve start frame=%lu stalled=%d ring_mb=%.2f", (unsigned long)frame, stalled_,
                   p_.ring.used() / 1e6);
        p_.store.reserve();
    }
}
