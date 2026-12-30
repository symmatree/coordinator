#include "log.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "esp_timer.h"

Log g_log;

void Log::add(const char *line, size_t n)
{
    taskENTER_CRITICAL(&mux_);
    if (len_ + n <= kBytes) {
        memcpy(text_[current_] + len_, line, n);
        len_ += n;
    } else {
        dropped_++;
    }
    taskEXIT_CRITICAL(&mux_);
}

void Log::line(const char *fmt, ...)
{
    char line[kLine];
    int n = snprintf(line, sizeof(line), "t=%lld ", (long long)esp_timer_get_time());
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2) {
        n = sizeof(line) - 2;
    }
    line[n++] = '\n';
    add(line, n);
}

void Log::result(const char *fmt, ...)
{
    if (nresults_ >= kResults) {
        return;
    }
    char *r = results_[nresults_++];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r, kLine, fmt, ap);
    va_end(ap);
    printf("%s\n", r);
    line("%s", r);
}

std::string_view Log::take()
{
    taskENTER_CRITICAL(&mux_);
    std::string_view taken(text_[current_], len_);
    current_ ^= 1;
    len_ = 0;
    taskEXIT_CRITICAL(&mux_);
    return taken;
}

void Log::print_results() const
{
    for (int i = 0; i < nresults_; i++) {
        printf("%s\n", results_[i]);
    }
}
