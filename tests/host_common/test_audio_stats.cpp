// The audio line of spec M18-D5 and D10: the totals both hosts log every 600 frames and at the end of the run.
#include <doctest/doctest.h>

#include "audio_stats.h"

TEST_CASE("M18-D5: the audio line shows late ticks with their maximum, underruns and the ADX wake percentiles") {
    host::AudioCounters c;
    c.mix.count = 1800;
    c.mix.over = 2;
    c.mix.max_ns = 12'340'000;
    c.underruns = 3;
    c.adx.count = 1080;
    c.adx.p50_ns = 120'000;
    c.adx.p99_ns = 1'500'000;
    c.adx.max_ns = 9'870'000;
    CHECK(host::format_audio_line(c) ==
          "audio: late mix ticks 2 (max 12.34 ms), underruns 3, adx wake p50 0.12 p99 1.50 max 9.87 ms (1080 wakes)");
    CHECK(host::format_audio_line(host::AudioCounters{}) ==
          "audio: late mix ticks 0 (max 0.00 ms), underruns 0, adx wake p50 0.00 p99 0.00 max 0.00 ms (0 wakes)");
}
