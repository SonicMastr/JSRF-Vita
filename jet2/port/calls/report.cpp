#include "report.h"

#include <stdio.h>

#include <algorithm>
#include <vector>

namespace jet2::calls {
namespace {

const char* name_of(Mode mode) {
    switch (mode) {
    case Mode::Thread: return "thread";
    case Mode::Check: return "check";
    default: return "inline";
    }
}

}  // namespace

std::string report_line(Mode mode, const Counters& now, const Counters& before, uint32_t frames,
                        const char* const* waiting_names) {
    const auto a_frame = [frames](uint64_t count) { return static_cast<double>(count) / frames; };

    // the waiting entries called in these frames, the most often first (ties by index). Each one that a frame still
    // calls makes the game thread wait for the device thread there, so the line names them all: up to kNamed, which
    // keeps it one line.
    constexpr size_t kNamed = 8;
    std::vector<uint32_t> called;
    uint64_t calls = 0;
    for (uint32_t i = 0; i < now.waits.size(); i++) {
        if (now.waits[i] == before.waits[i]) continue;
        called.push_back(i);
        calls += now.waits[i] - before.waits[i];
    }
    const auto times = [&](uint32_t i) { return now.waits[i] - before.waits[i]; };
    std::stable_sort(called.begin(), called.end(), [&](uint32_t a, uint32_t b) { return times(a) > times(b); });
    std::string names;
    for (size_t k = 0; k < called.size() && k < kNamed; k++) {
        char entry[80];
        snprintf(entry, sizeof entry, "%s%s %.1f", k ? ", " : "", waiting_names[called[k]], a_frame(times(called[k])));
        names += entry;
    }
    if (names.empty()) names = "none";

    char line[1024];   // eight names of up to 40 characters and their counts, and some 450 of the rest
    snprintf(line, sizeof line,
             "calls: %s; a frame: %.1f records, %.1f KB, %.1f state words in %.1f runs, %.1f contexts; %.1f waits "
             "%.1f ms (%s); frame wait %.2f ms; %.1f announcements waited %.1f ms; ring full %llu; device thread %.1f "
             "ms busy; check %llu changed; %.1f dynamic locks, %.1f draws copied %.1f KB, %.1f made by reference; %llu "
             "answers differing",
             name_of(mode), a_frame(now.records - before.records),
             a_frame(now.record_bytes - before.record_bytes) / 1024.0, a_frame(now.state_words - before.state_words),
             a_frame(now.state_word_runs - before.state_word_runs), a_frame(now.contexts - before.contexts),
             a_frame(calls), a_frame(now.waiting_us - before.waiting_us) / 1000.0, names.c_str(),
             a_frame(now.frame_wait_us - before.frame_wait_us) / 1000.0,
             a_frame(now.announcements_waited - before.announcements_waited),
             a_frame(now.announcement_us - before.announcement_us) / 1000.0,
             static_cast<unsigned long long>(now.ring_full_waits - before.ring_full_waits),
             a_frame(static_cast<uint32_t>(now.device_busy_us - before.device_busy_us)) / 1000.0,
             static_cast<unsigned long long>(now.check_differences),
             a_frame(now.dynamic_locks - before.dynamic_locks), a_frame(now.copied_draws - before.copied_draws),
             a_frame(now.copied_bytes - before.copied_bytes) / 1024.0,
             a_frame(now.reference_draws - before.reference_draws),
             static_cast<unsigned long long>(now.answers_differing));
    return line;
}

std::string records_by_type_line(const Counters& now, const Counters& before, uint32_t frames) {
    // a count may have wrapped: its difference is still right
    const auto written = [&](uint32_t type) { return now.records_by_type[type] - before.records_by_type[type]; };
    std::vector<uint32_t> types;
    for (uint32_t type = 0; type < kRecordTypeCount; type++)
        if (written(type) != 0) types.push_back(type);
    std::stable_sort(types.begin(), types.end(), [&](uint32_t a, uint32_t b) { return written(a) > written(b); });

    std::string line = "calls: records a frame by type:";
    for (size_t k = 0; k < types.size(); k++) {
        char entry[64];
        snprintf(entry, sizeof entry, "%s %s %.1f", k ? "," : "", kRecordNames[types[k]],
                 static_cast<double>(written(types[k])) / frames);
        line += entry;
    }
    if (types.empty()) line += " none";
    return line;
}

}  // namespace jet2::calls
