#include "recording.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

#include "esp_cache.h"
#include "esp_timer.h"
#include "freertos/task.h"

#include "geometry.hpp"
#include "log.hpp"
#include "stream_format.hpp"

static constexpr off_t kReservedPerFrame = 8 * 1024 * 1024;
static constexpr int64_t kLogEveryUs = 5000000;  // at most, plus one at the end

bool Recording::open()
{
    mkdir(RECORDINGS, 0775);
    int64_t t0 = esp_timer_get_time();
    unlink(kPath);
    int64_t t1 = esp_timer_get_time();
    const off_t size = kFrames * kReservedPerFrame;
    int fd = ::open(kPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    bool ok = fd >= 0 && lseek(fd, size - 1, SEEK_SET) == size - 1 && ::write(fd, "", 1) == 1;
    if (fd >= 0) {
        ok = fsync(fd) == 0 && ok;
        close(fd);
    }
    int64_t t2 = esp_timer_get_time();
    fd_ = ok ? ::open(kPath, O_WRONLY) : -1;
    g_log.result("RESULT test=\"stream open\" ok=%d reserved_bytes=%lld delete_old_ms=%.0f reserve_ms=%.0f "
                 "reopen_ms=%.0f",
                 fd_ >= 0, (long long)size, (t1 - t0) / 1000.0, (t2 - t1) / 1000.0,
                 (esp_timer_get_time() - t2) / 1000.0);
    return fd_ >= 0;
}

void Recording::begin()
{
    items_ = xQueueCreate(16, sizeof(Item));
    written_all_ = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(
        [](void *self) {
            ((Recording *)self)->write_items();
            vTaskDelete(nullptr);
        },
        "sd_writer", 6144, this, 5, nullptr, 1);
    flush_log();
}

// Each frame: wait for its end, split and encode its four planes, push them to the writer. The next
// frame starts arriving about one period less the readout after this one ended; the split has to be done by
// then.
void Recording::run()
{
    began_us_ = last_flush_us_ = esp_timer_get_time();
    g_log.result("sensor streaming at t=%.3f s", began_us_ / 1e6);
    while (frames_ < kFrames && !failure_) {
        auto frame = camera_.wait(3000);
        if (!frame) {
            failure_ = "no frame within 3 s";
            break;
        }
        record(*frame);
        if (esp_timer_get_time() - last_flush_us_ >= kLogEveryUs) {
            flush_log();
            last_flush_us_ = esp_timer_get_time();
        }
    }
}

void Recording::record(const Camera::Frame &frame)
{
    const int64_t end = frame.end_us, t0 = esp_timer_get_time();
    const int64_t period = last_end_us_ ? end - last_end_us_ : 1000000;
    if (!first_end_us_) {
        first_end_us_ = end;
        g_log.result("RESULT test=\"first frame\" after_streaming_ms=%.0f after_boot_ms=%.0f",
                     (end - began_us_) / 1000.0, end / 1000.0);
    }
    last_end_us_ = end;
    last_number_ = frame.number;
    dropped_ += frame.missed;  // they ended while the last one was being handled
    late_start_.add(t0 - end);

    int64_t ring_wait = 0, split_done = 0;
    uint32_t bytes[kPlanes] = {};
    for (unsigned p = 0; p < kPlanes; p++) {
        encoder_.split(camera_.raw(), p);
        split_done = esp_timer_get_time();
        if (frames_ == 0) {
            split_wrong_ += encoder_.check(camera_.raw(), p);
        }
        Item item = {.kind = Item::kPlane, .frame = frames_, .plane = (int)p, .jpeg_bytes = 0,
                     .slot = ring_.reserve(&ring_wait)};
        uint8_t *header = ring_.at(item.slot);
        if (!encoder_.encode(header + stream::kHeader, item.slot.room - stream::kHeader, &item.jpeg_bytes)) {
            failure_ = "encode";
            break;
        }
        bytes[p] = item.jpeg_bytes;
        stream::write_plane_header(header, frames_, p, item.jpeg_bytes);
        esp_cache_msync(header, stream::kHeader, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        ring_.push(item.slot, stream::record_bytes(item.jpeg_bytes), p == 0);
        xQueueSend(items_, &item, portMAX_DELAY);
    }

    // Gain for a later frame, from this one, while the buffer still holds it. The CPU reads it
    // through the cache, so the DMA'd frame is synced first.
    esp_cache_msync((void *)camera_.raw(), kFrameBytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
    camera_.set_gain(gain_.update(camera_.raw()));
    median_sum_ += gain_.green_median();

    const int64_t split = split_done - end, window = period - kReadoutUs;
    split_.add(split);
    if (split > window) {
        overrun_++;
        printf("  frame %03d overrun: split done %.0f ms after its end, window %.0f ms\n", frames_, split / 1000.0,
               window / 1000.0);
    }
    const int64_t compute = esp_timer_get_time() - t0 - ring_wait;
    compute_.add(compute);
    ring_wait_us_ += ring_wait;
    g_log.line("frame %d sensor_frame=%d end_us=%lld split_done_ms=%.1f compute_ms=%.1f ring_wait_ms=%.1f "
               "gain_code=%u green_median=%u planes=%lu,%lu,%lu,%lu dropped=%d overrun=%d",
               frames_, frame.number, (long long)end, split / 1000.0, compute / 1000.0, ring_wait / 1000.0,
               gain_.code(), gain_.green_median(), (unsigned long)bytes[0], (unsigned long)bytes[1],
               (unsigned long)bytes[2], (unsigned long)bytes[3], dropped_, overrun_);
    frames_++;
}

void Recording::flush_log()
{
    Item item = {};
    item.kind = Item::kLog;
    xQueueSend(items_, &item, portMAX_DELAY);
}

void Recording::end()
{
    g_log.line("capture end frames=%d dropped=%d overrun=%d failure=%s", frames_, dropped_, overrun_,
               failure_ ? failure_ : "none");
    flush_log();
    Item stop = {};
    stop.kind = Item::kStop;
    xQueueSend(items_, &stop, portMAX_DELAY);
    xSemaphoreTake(written_all_, portMAX_DELAY);
}

// ---- The writer, in a task of its own on the other core.

void Recording::write_items()
{
    for (;;) {
        Item item;
        xQueueReceive(items_, &item, portMAX_DELAY);
        if (item.kind == Item::kPlane) {
            write_plane(item);
        } else if (item.kind == Item::kLog) {
            write_log();
        } else {
            break;
        }
    }
    static uint8_t end_record[stream::kSector] __attribute__((aligned(128)));
    stream::write_end_record(end_record, written_);
    write(end_record, sizeof(end_record));
    fsync(fd_);
    close(fd_);
    fd_ = -1;
    xSemaphoreGive(written_all_);
}

// After a failure nothing more is written.
void Recording::write(const void *data, size_t n)
{
    if (!write_failure_ && ::write(fd_, data, n) != (ssize_t)n) {
        write_failure_ = "write";
    }
}

void Recording::write_plane(const Item &item)
{
    int64_t t0 = esp_timer_get_time();
    write(ring_.at(item.slot), stream::record_bytes(item.jpeg_bytes));
    frame_write_us_ += esp_timer_get_time() - t0;
    jpeg_bytes_ += item.jpeg_bytes;
    const bool last = item.plane == (int)kPlanes - 1;
    ring_.free(item.slot, last);
    if (last) {
        printf("  frame %03d written in %.1f ms, ring %.1f MB\n", item.frame, frame_write_us_ / 1000.0,
               ring_.used() / 1e6);
        g_log.line("written frame=%d write_ms=%.1f ring_mb=%.2f", item.frame, frame_write_us_ / 1000.0,
                   ring_.used() / 1e6);
        write_.add(frame_write_us_);
        frame_write_us_ = 0;
        written_++;
    }
}

void Recording::write_log()
{
    static uint8_t buf[stream::record_bytes(Log::kBytes)] __attribute__((aligned(128)));
    std::string_view text = g_log.take();
    if (text.empty()) {
        return;
    }
    const size_t n = stream::record_bytes(text.size());
    stream::write_log_header(buf, log_records_++, text.size());
    memcpy(buf + stream::kHeader, text.data(), text.size());
    memset(buf + stream::kHeader + text.size(), 0, n - stream::kHeader - text.size());
    write(buf, n);
}

// ---- After it.

void Recording::read_back() const
{
    int fd = ::open(kPath, O_RDONLY);
    if (fd < 0) {
        return;
    }
    stream::Extent e = stream::walk(fd);
    g_log.result("RESULT test=\"stream readback\" planes=%d frames=%d log_records=%d "
                 "log_bytes=%u end_bytes=%lld log_lines_dropped=%u",
                 e.planes, e.planes / 4, e.log_records, (unsigned)e.log_bytes, (long long)e.end, g_log.dropped());
    close(fd);
}

void Recording::log_result() const
{
    if (failure_ || write_failure_) {
        g_log.result("RESULT test=\"capture\" failed=\"%s\"", failure_ ? failure_ : write_failure_);
    }
    const int n = frames_ ? frames_ : 1, w = written_ ? written_ : 1;
    g_log.result("RESULT test=\"capture, 1 frame a second, quality %d\" frames=%d dropped=%d "
                 "overrun=%d written=%d fps=%.3f compute_ms_mean=%.1f compute_ms_max=%.1f "
                 "split_done_ms_max=%.0f start_late_ms_max=%.0f ring_wait_ms_total=%.0f "
                 "write_ms_mean=%.1f write_ms_max=%.1f bytes_per_frame=%llu ring_peak_MB=%.1f "
                 "ring_peak_frames=%d sensor_frames=%d",
                 PlaneEncoder::kQuality, frames_, dropped_, overrun_, written_,
                 frames_ > 1 ? (frames_ - 1) * 1e6 / (last_end_us_ - first_end_us_) : 0.0, compute_.sum / 1000.0 / n,
                 compute_.worst / 1000.0, split_.worst / 1000.0, late_start_.worst / 1000.0, ring_wait_us_ / 1000.0,
                 write_.sum / 1000.0 / w, write_.worst / 1000.0, (unsigned long long)(jpeg_bytes_ / w),
                 ring_.peak_used() / 1e6, ring_.peak_frames(), last_number_);
    g_log.result("RESULT test=\"exposure\" exposure_lines=%u gain_code_last=%u gain_last=%.2f "
                 "green_median_mean=%u",
                 Camera::kExposureLines, gain_.code(), gain_.gain(), median_sum_ / n);
    const PlaneEncoder::Times &t = encoder_.times();
    g_log.result("RESULT test=\"split breakdown, per frame\" wait_in_ms=%.1f extract_ms=%.1f "
                 "wait_out_ms=%.1f check_sampled_wrong=%u",
                 t.in_us / 1000.0 / n, t.pick_us / 1000.0 / n, t.out_us / 1000.0 / n, split_wrong_);
}
