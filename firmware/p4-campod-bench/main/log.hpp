// The run's log: text lines, each "t=<us since boot> <text>", collected in RAM and written into the
// recording as log records, in order with the planes (stream_format.hpp). No separate file: one
// sequential stream is what the card writes fastest.
#pragma once

#include <cstddef>
#include <string_view>

#include "freertos/FreeRTOS.h"

class Log {
   public:
    static constexpr size_t kBytes = 16384;

    void line(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    // A line for the console too, now and in each summary.
    void result(const char *fmt, ...) __attribute__((format(printf, 2, 3)));

    // The lines collected so far; new ones go to the other buffer. Good until the next take().
    std::string_view take();
    unsigned dropped() const { return dropped_; }  // lines that did not fit
    void print_results() const;

   private:
    static constexpr int kResults = 24, kLine = 400;

    void add(const char *line, size_t n);

    char text_[2][kBytes];
    size_t len_ = 0;
    int current_ = 0;
    unsigned dropped_ = 0;
    char results_[kResults][kLine];
    int nresults_ = 0;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};

extern Log g_log;
