// The pod's log, for every module: lines that go into the recording (pod::LogBuffer, and recording.cpp).
#pragma once

#include <optional>

#include "log_buffer.hpp"

class Log {
   public:
    void begin();  // before anything logs

    void line(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    // One to be seen without a recording: on the bus and the console as well.
    void event(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    void add(std::string_view line, bool event);

    pod::LogBuffer &buffer() { return *buffer_; }

   private:
    std::optional<pod::LogBuffer> buffer_;
};

extern Log g_log;
