// The log's lines, from when they are written until a recording takes them. When they outgrow the memory
// the oldest go, and how many is a line of its own. Some are for a bus too: what goes there is the
// line that is here, so a bus never carries what the log hasn't.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace pod {

class LogBuffer {
   public:
    LogBuffer(char *memory, size_t bytes) : memory_(memory), size_(bytes) {}

    // "t=<us> <line>\n".
    void add(int64_t t_us, std::string_view line, bool for_bus);

    // Whole lines, oldest first, as many as fit in `to`. Returns the bytes.
    size_t take(char *to, size_t room);

    std::optional<std::string> take_for_bus();

   private:
    static constexpr size_t kBusLines = 48;

    void put(std::string_view text);
    size_t first_line() const;  // its length

    std::mutex mutex_;
    char *const memory_;
    const size_t size_;
    size_t start_ = 0, used_ = 0;
    uint32_t dropped_ = 0;  // since a take() said so
    std::deque<std::string> bus_;
};

}  // namespace pod
