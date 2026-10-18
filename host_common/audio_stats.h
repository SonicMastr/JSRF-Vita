#pragma once
// M18's audio counters (spec M18-D5 "Audio counters and thresholds", D10), committed in T0a so that base has them; pass
// rule 5 holds a candidate to them. Totals since the run started, logged by both hosts every 600 presented frames and
// at the end of the run:
//   audio: late mix ticks <n> (max <ms> ms), underruns <n>, adx wake p50 <a> p99 <b> max <c> ms (<k> wakes)
//   - late mix ticks: mix clock DPCs that ran more than 10 ms after their 10 ms boundary (xdsound's mix_engine.cpp),
//     and the latest any ran (D5: no tick later than 10 ms);
//   - underruns: the playback device asking for more than was queued, after its first 2 s of audio (D5: 0);
//   - adx wake: CRI's ADX server's wake-to-run time, from the NtResumeThread that ended its self-suspension to its
//     return from NtSuspendThread, to the 20 us bin (D5: p99 within 1 ms of base, max at most 16.68 ms).
#include <xkrnl/latency.h>

#include <cstdint>
#include <string>

namespace host {

struct AudioCounters {
    xkrnl::LatencySummary mix;   // `over`: the late ticks
    uint64_t underruns = 0;
    xkrnl::LatencySummary adx;
};

AudioCounters read_audio_counters();   // xdsound's and xkrnl's counters now
std::string format_audio_line(const AudioCounters& counters);

}  // namespace host
