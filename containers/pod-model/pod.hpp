// What a pod can be told and what it says, whatever carries it: docs/pod-model.md.
#pragma once

#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pod {

// Of an operation: done, or why not.
struct Result {
    enum Error { kNone, kBusy, kInvalid, kNotFound, kFailed } error = kNone;
    std::string why;
    bool ok() const { return error == kNone; }
};

struct Setting {
    const char *name;
    int32_t min, max, initial;
    std::atomic<int32_t> value;

    Setting(const char *n, int32_t lo, int32_t hi, int32_t at) : name(n), min(lo), max(hi), initial(at), value(at) {}
    operator int32_t() const { return value; }
};

struct File {
    std::string name;
    uint64_t bytes;
};

enum class Doing : uint8_t { kIdle, kWaiting, kRecording };

// Measurements, once a second. for_each_field() names them.
struct Status {
    std::string wanted, recording, why;  // stream IDs, and why they differ if they do
    Doing doing = Doing::kIdle;
    bool card_mounted = false, camera_streaming = false, time_known = false, reserving = false, updating = false,
         on_trial = false, held_back = false;
    // The recording, or the last one.
    uint32_t first_second = 0;  // its first frame's
    uint32_t good = 0, overwritten = 0, never_split = 0, not_written = 0, files = 0;
    // The last frame, and the pulse.
    uint32_t sensor_frame = 0, second = 0;
    float offset_us = 0;
    uint32_t frame_lines = 0, odd_pulses = 0;
    // The card. The slowest write and the fullest the buffer has been are since the last status.
    uint32_t card_mhz = 0, card_free_mb = 0, slowest_write_ms = 0, buffer_peak_percent = 0;
    // The sensor.
    uint32_t exposure_lines = 0, gain_code = 0, i2c_errors = 0, link_errors = 0;
    int32_t sensor_celsius = 0;
    // The board.
    int32_t chip_celsius = 0;
    uint32_t reset_reason = 0, uptime_s = 0, bus_errors = 0;
};

// f(name, value) for each, value a std::string, bool, uint32_t, int32_t or float.
template <typename F>
void for_each_field(const Status &s, F f)
{
    static constexpr const char *kDoing[] = {"idle", "waiting", "recording"};
    f("wanted", s.wanted), f("doing", std::string(kDoing[(int)s.doing])), f("recording", s.recording), f("why", s.why);
    f("card_mounted", s.card_mounted), f("camera_streaming", s.camera_streaming), f("time_known", s.time_known);
    f("reserving", s.reserving), f("updating", s.updating), f("on_trial", s.on_trial), f("held_back", s.held_back);
    f("first_second", s.first_second), f("good", s.good), f("overwritten", s.overwritten);
    f("never_split", s.never_split), f("not_written", s.not_written), f("files", s.files);
    f("sensor_frame", s.sensor_frame), f("second", s.second), f("offset_us", s.offset_us);
    f("frame_lines", s.frame_lines), f("odd_pulses", s.odd_pulses);
    f("card_mhz", s.card_mhz), f("card_free_mb", s.card_free_mb), f("slowest_write_ms", s.slowest_write_ms);
    f("buffer_peak_percent", s.buffer_peak_percent);
    f("exposure_lines", s.exposure_lines), f("gain_code", s.gain_code), f("i2c_errors", s.i2c_errors);
    f("link_errors", s.link_errors), f("sensor_celsius", s.sensor_celsius);
    f("chip_celsius", s.chip_celsius), f("reset_reason", s.reset_reason), f("uptime_s", s.uptime_s);
    f("bus_errors", s.bus_errors);
}

std::string to_log_line(const Status &s);  // "status wanted=... doing=..."
std::string to_json(const Status &s);
std::string json_string(std::string_view s);  // quoted and escaped

// What doesn't change while a pod runs.
struct Identity {
    const char *kind;  // "campod.p4"
    uint8_t board_id[16];
    uint64_t image_id;  // the start of the firmware's SHA-256
    uint8_t chip_major, chip_minor;
};

// What the model asks of a pod's own hardware.
class Device {
   public:
    virtual ~Device() = default;
    virtual void log(std::string_view line) = 0;
    virtual Status status() = 0;  // all but what Pod knows itself. Called once a second, for every channel
    virtual void time(uint64_t utc_us, uint64_t at_us) = 0;  // it was utc_us when the pod's clock read at_us
    virtual void restart() = 0;  // soon after, so that the answer gets out
    // The card. Each may take seconds.
    virtual std::vector<File> list() = 0;
    virtual bool remove(const std::string &name) = 0;
    // New firmware, in order. Each returns null or what was wrong.
    virtual const char *update_begin() = 0;
    virtual const char *update_write(const uint8_t *data, size_t n) = 0;
    virtual const char *update_end() = 0;
    virtual void update_abandon() = 0;
};

class Pod {
   public:
    static constexpr size_t kIdMax = 32;

    Pod(Device &device, const Identity &identity, std::initializer_list<Setting *> settings)
        : device_(device), identity_(identity), settings_(settings)
    {
    }

    // ---- For the channels.
    Result want(std::string_view stream_id);  // empty: don't record
    Result set(std::string_view name, int32_t value);
    const std::vector<Setting *> &settings() const { return settings_; }
    Setting *setting(std::string_view name) const;
    void note(std::string_view text);
    void time(uint64_t utc_us, uint64_t at_us) { device_.time(utc_us, at_us); }
    Result restart(std::string_view asked_by);
    Result list(std::vector<File> *files);
    Result remove(const std::string &name);
    Result may_read() const;  // a recording's bytes
    Status status() const;  // the last taken
    const Identity &identity() const { return identity_; }

    Result update_begin(std::string_view from);
    Result update_write(const uint8_t *data, size_t n);
    Result update_end();  // and restarts into it
    void update_abandon(std::string_view why);

    // ---- For the pod itself.
    // What to record as; empty for nothing, which it is while an update is being taken.
    std::string to_record() const;
    bool begin_recording(std::string_view stream_id);  // false if that is no longer what is wanted
    void not_recording(std::string_view why = {});     // idle, or waiting for why
    Status take_status();  // once a second; logs it

   private:
    Result busy() const;  // with mutex_ held

    Device &device_;
    const Identity identity_;
    const std::vector<Setting *> settings_;
    mutable std::mutex mutex_;
    std::string wanted_, recording_, why_;
    Doing doing_ = Doing::kIdle;
    bool updating_ = false;
    Status last_;
};

}  // namespace pod
