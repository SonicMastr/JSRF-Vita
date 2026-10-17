#include "smoke_log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>

namespace {
SmokeLogSink g_sink = nullptr;
}

void set_smoke_log_sink(SmokeLogSink sink) { g_sink = sink; }

void smoke_log(const char* format, ...) {
    if (!g_sink) return;
    // The longest line the checks write is about 260 characters (sampler_checks.cpp's case lines).
    char line[1024];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(line, sizeof line, format, arguments);
    va_end(arguments);
    g_sink(line);
}

uint64_t smoke_time_us() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}
