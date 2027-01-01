#include "pod.hpp"

#include <algorithm>
#include <cstdio>
#include <type_traits>

namespace pod {

static bool valid_id(std::string_view id)
{
    return id.size() <= Pod::kIdMax && id != "next" &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == id.npos;
}

static std::string text_of(float v)
{
    char s[24];
    snprintf(s, sizeof(s), "%.2f", (double)v);
    return s;
}

std::string json_string(std::string_view s)
{
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if ((unsigned char)c < 0x20) {
            char u[8];
            snprintf(u, sizeof(u), "\\u%04x", (unsigned)c);
            out += u;
        } else {
            out += c;
        }
    }
    return out + '"';
}

std::string to_log_line(const Status &s)
{
    std::string out = "status";
    for_each_field(s, [&out](const char *name, const auto &v) {
        out.append(" ").append(name).append("=");
        if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::string>) {
            out += json_string(v);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(v)>, float>) {
            out += text_of(v);
        } else {
            out += std::to_string(v);
        }
    });
    return out;
}

std::string to_json(const Status &s)
{
    std::string out = "{";
    for_each_field(s, [&out](const char *name, const auto &v) {
        out.append(out.size() > 1 ? ", " : "").append(json_string(name)).append(": ");
        if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::string>) {
            out += json_string(v);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(v)>, bool>) {
            out += v ? "true" : "false";
        } else if constexpr (std::is_same_v<std::decay_t<decltype(v)>, float>) {
            out += text_of(v);
        } else {
            out += std::to_string(v);
        }
    });
    return out + "}";
}

Result Pod::want(std::string_view id)
{
    if (!valid_id(id)) {
        return {Result::kInvalid, "a stream ID is up to 32 letters, digits, - and _"};
    }
    {
        std::lock_guard lock(mutex_);
        if (id == wanted_) {
            return {};
        }
        wanted_ = id;
    }
    device_.log("told record=" + json_string(id));
    return {};
}

Setting *Pod::setting(std::string_view name) const
{
    auto it = std::find_if(settings_.begin(), settings_.end(), [name](Setting *s) { return name == s->name; });
    return it == settings_.end() ? nullptr : *it;
}

Result Pod::set(std::string_view name, int32_t value)
{
    Setting *s = setting(name);
    if (!s) {
        return {Result::kNotFound, "no such setting"};
    }
    if (value < s->min || value > s->max) {
        return {Result::kInvalid, "out of range"};
    }
    if (const int32_t was = s->value.exchange(value); was != value) {
        device_.log("told " + std::string(name) + "=" + std::to_string(value) + " was=" + std::to_string(was));
    }
    return {};
}

void Pod::note(std::string_view text) { device_.log("note " + json_string(text)); }

Result Pod::restart(std::string_view asked_by)
{
    device_.log("told restart by=" + json_string(asked_by));
    device_.restart();
    return {};
}

Result Pod::busy() const
{
    if (updating_) {
        return {Result::kBusy, "taking an update"};
    }
    if (doing_ == Doing::kRecording) {
        return {Result::kBusy, "recording " + recording_};
    }
    return {};
}

Result Pod::may_read() const
{
    std::lock_guard lock(mutex_);
    return busy();
}

Result Pod::list(std::vector<File> *files)
{
    Result r = may_read();
    if (r.ok()) {
        *files = device_.list();
    }
    return r;
}

Result Pod::remove(const std::string &name)
{
    if (Result r = may_read(); !r.ok()) {
        return r;
    }
    const bool gone = device_.remove(name);
    device_.log("told remove=" + json_string(name) + " removed=" + std::to_string(gone));
    return gone ? Result{} : Result{Result::kNotFound, "no such recording"};
}

Result Pod::update_begin(std::string_view from)
{
    {
        std::lock_guard lock(mutex_);
        if (Result r = busy(); !r.ok()) {
            return r;
        }
        updating_ = true;  // from here nothing starts recording
    }
    device_.log("told update from=" + json_string(from));
    if (const char *why = device_.update_begin()) {
        std::lock_guard lock(mutex_);
        updating_ = false;
        return {Result::kFailed, why};
    }
    return {};
}

Result Pod::update_write(const uint8_t *data, size_t n)
{
    const char *why = device_.update_write(data, n);
    return why ? Result{Result::kFailed, why} : Result{};
}

Result Pod::update_end()
{
    if (const char *why = device_.update_end()) {
        return {Result::kFailed, why};
    }
    return restart("the update");
}

void Pod::update_abandon(std::string_view why)
{
    device_.update_abandon();
    device_.log("update given up why=" + json_string(why));
    std::lock_guard lock(mutex_);
    updating_ = false;
}

std::string Pod::to_record() const
{
    std::lock_guard lock(mutex_);
    return updating_ ? std::string() : wanted_;
}

bool Pod::begin_recording(std::string_view id)
{
    std::lock_guard lock(mutex_);
    if (updating_ || id != wanted_) {
        return false;
    }
    doing_ = Doing::kRecording;
    recording_ = id;
    why_.clear();
    return true;
}

void Pod::not_recording(std::string_view why)
{
    std::lock_guard lock(mutex_);
    doing_ = why.empty() ? Doing::kIdle : Doing::kWaiting;
    recording_.clear();
    why_ = why;
}

Status Pod::take_status()
{
    Status s = device_.status();
    {
        std::lock_guard lock(mutex_);
        s.wanted = wanted_;
        s.recording = recording_;
        s.doing = doing_;
        s.why = why_;
        if (updating_ && !wanted_.empty()) {
            s.doing = Doing::kWaiting;
            s.why = "taking an update";
        }
        s.updating = updating_;
        last_ = s;
    }
    device_.log(to_log_line(s));
    return s;
}

Status Pod::status() const
{
    std::lock_guard lock(mutex_);
    return last_;
}

}  // namespace pod
