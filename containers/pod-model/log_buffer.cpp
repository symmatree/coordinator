#include "log_buffer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace pod {

size_t LogBuffer::first_line() const
{
    const size_t to_end = std::min(used_, size_ - start_);
    if (const void *e = memchr(memory_ + start_, '\n', to_end)) {
        return (const char *)e - (memory_ + start_) + 1;
    }
    const void *e = memchr(memory_, '\n', used_ - to_end);
    return to_end + ((const char *)e - memory_) + 1;
}

void LogBuffer::put(std::string_view text)
{
    const size_t at = (start_ + used_) % size_, first = std::min(text.size(), size_ - at);
    memcpy(memory_ + at, text.data(), first);
    memcpy(memory_, text.data() + first, text.size() - first);
    used_ += text.size();
}

void LogBuffer::add(int64_t t_us, std::string_view line, bool for_bus)
{
    char stamp[32];
    const size_t n = snprintf(stamp, sizeof(stamp), "t=%lld ", (long long)t_us);
    std::string clean(line.substr(0, std::min<size_t>(line.size(), 1024)));
    std::replace(clean.begin(), clean.end(), '\n', ' ');
    std::lock_guard lock(mutex_);
    const size_t need = n + clean.size() + 1;
    if (need > size_) {
        return;
    }
    while (used_ + need > size_) {
        const size_t gone = first_line();
        start_ = (start_ + gone) % size_;
        used_ -= gone;
        dropped_++;
    }
    put({stamp, n});
    put(clean);
    put("\n");
    if (for_bus) {
        if (bus_.size() == kBusLines) {
            bus_.pop_front();
        }
        bus_.push_back(std::move(clean));
    }
}

size_t LogBuffer::take(char *to, size_t room)
{
    std::lock_guard lock(mutex_);
    size_t n = 0;
    if (dropped_) {
        n = snprintf(to, room, "log lines_dropped=%lu\n", (unsigned long)dropped_);
        dropped_ = 0;
    }
    while (used_) {
        const size_t line = first_line();
        if (n + line > room) {
            break;
        }
        const size_t first = std::min(line, size_ - start_);
        memcpy(to + n, memory_ + start_, first);
        memcpy(to + n + first, memory_, line - first);
        start_ = (start_ + line) % size_;
        used_ -= line;
        n += line;
    }
    return n;
}

std::optional<std::string> LogBuffer::take_for_bus()
{
    std::lock_guard lock(mutex_);
    if (bus_.empty()) {
        return std::nullopt;
    }
    std::string line = std::move(bus_.front());
    bus_.pop_front();
    return line;
}

}  // namespace pod
