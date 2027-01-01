#include "log.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "esp_heap_caps.h"
#include "esp_timer.h"

// The status is logged each second, recording or not, at about 600 bytes: half an hour of waiting.
static constexpr size_t kBytes = 1024 * 1024;

Log g_log;

void Log::begin()
{
    char *memory = (char *)heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM);
    if (!memory) {
        abort();
    }
    buffer_.emplace(memory, kBytes);
}

void Log::add(std::string_view line, bool event)
{
    buffer_->add(esp_timer_get_time(), line, event);
    if (event) {
        printf("%.*s\n", (int)line.size(), line.data());
    }
}

static std::string_view format(char (&to)[400], const char *fmt, va_list ap)
{
    const int n = vsnprintf(to, sizeof(to), fmt, ap);
    return {to, n < 0 ? 0 : std::min<size_t>(n, sizeof(to) - 1)};
}

void Log::line(const char *fmt, ...)
{
    char text[400];
    va_list ap;
    va_start(ap, fmt);
    add(format(text, fmt, ap), false);
    va_end(ap);
}

void Log::event(const char *fmt, ...)
{
    char text[400];
    va_list ap;
    va_start(ap, fmt);
    add(format(text, fmt, ap), true);
    va_end(ap);
}
