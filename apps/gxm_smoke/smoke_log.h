#pragma once
// What the fixture checks need from the platform, so that they build on the desktop as well as on the Vita (the key
// collector, collect_main.cpp, runs them without a device): a printf-style log line and a microsecond clock. The Vita
// app (main.cpp) installs a sink that calls sceClibPrintf; without a sink the lines are dropped.
#include <cstdint>

using SmokeLogSink = void (*)(const char* line);
void set_smoke_log_sink(SmokeLogSink sink);

#if defined(__GNUC__)
void smoke_log(const char* format, ...) __attribute__((format(printf, 1, 2)));
#else
void smoke_log(const char* format, ...);
#endif

// A monotonic clock in microseconds, for the lines that report how long a check took (never a pass criterion).
uint64_t smoke_time_us();
