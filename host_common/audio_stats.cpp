#include "audio_stats.h"

#include <xdsound/xdsound.h>

#include <cstdio>

namespace host {

AudioCounters read_audio_counters() {
    AudioCounters c;
    c.mix = xdsound::mix_tick_lateness();
    c.underruns = xdsound::audio_underruns();
    c.adx = xkrnl::self_resume_latency().summary();
    return c;
}

std::string format_audio_line(const AudioCounters& c) {
    const auto ms = [](uint64_t ns) { return double(ns) / 1e6; };
    char line[256];
    std::snprintf(line, sizeof line,
                  "audio: late mix ticks %llu (max %.2f ms), underruns %llu, adx wake p50 %.2f p99 %.2f max %.2f ms "
                  "(%llu wakes)",
                  static_cast<unsigned long long>(c.mix.over), ms(c.mix.max_ns),
                  static_cast<unsigned long long>(c.underruns), ms(c.adx.p50_ns), ms(c.adx.p99_ns), ms(c.adx.max_ns),
                  static_cast<unsigned long long>(c.adx.count));
    return line;
}

}  // namespace host
