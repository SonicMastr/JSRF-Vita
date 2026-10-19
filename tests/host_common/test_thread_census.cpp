// The thread census's arithmetic (spec M18-D1; M17 Task F0) on synthetic samples: the PS Vita's numbers come from
// sceKernelGetThreadInfo and sceKernelGetSystemInfo, which no desktop has, so the window lines are checked here from
// samples a test makes, as the Vita's frame_presented hook would take them.
#include <doctest/doctest.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "thread_census.h"

using host::CensusSample;
using host::CpuSample;
using host::ThreadSample;
using Holder = rhi::FrameQueue::Holder;

namespace {

ThreadSample thread(uint64_t id, const char* name, uint64_t run_us, int cpu, int changes, int priority,
                    uint32_t affinity) {
    ThreadSample t;
    t.id = id;
    t.name = name;
    t.has_stats = true;
    t.run_us = run_us;
    t.last_cpu = cpu;
    t.cpu_changes = changes;
    t.priority = priority;
    t.affinity = affinity;
    return t;
}

// 100 frames over 2 s (20 ms a frame), three CPUs.
std::pair<CensusSample, CensusSample> two_samples() {
    CensusSample a, b;
    a.frame = 1681;
    b.frame = 1781;
    a.tick = 1700u;
    b.tick = 1800u;
    a.now_ns = 10'000'000'000;
    b.now_ns = 12'000'000'000;
    a.threads = {thread(0x40010003, "xbe entry", 5'000'000, 1, 10, 160, 0),
                 thread(0x40010005, "main (render)", 3'000'000, 0, 4, 160, 0)};
    b.threads = {thread(0x40010003, "xbe entry", 6'900'000, 1, 14, 160, 0),   // 1.9 s: 19 ms a frame
                 thread(0x40010005, "main (render)", 4'700'000, 2, 9, 160, 0),   // 1.7 s: 17 ms a frame
                 thread(0x40010009, "xbox thread", 50'000, 2, 1, 191, 0x70000)};   // new in the window: 0.5 ms
    a.cpus = {CpuSample{1'000'000, 100}, CpuSample{2'000'000, 200}, CpuSample{3'000'000, 300}};
    b.cpus = {CpuSample{1'100'000, 300}, CpuSample{2'050'000, 450}, CpuSample{4'000'000, 900}};
    // idle: 0.1 s, 0.05 s, 1.0 s -> 1, 0.5, 10 ms a frame; busy 1.9 + 1.95 + 1.0 = 4.85 s
    a.waits.acquire_waits = 10;
    a.waits.acquire_ns[size_t(Holder::GpuFence)] = 1'000'000;
    a.waits.acquire_ns[size_t(Holder::Executing)] = 2'000'000;
    b.waits = a.waits;
    b.waits.acquire_waits = 60;
    b.waits.acquire_ns[size_t(Holder::GpuFence)] += 20'000'000;    // 0.2 ms a frame
    b.waits.acquire_ns[size_t(Holder::Queued)] += 3'000'000;       // 0.03
    b.waits.acquire_ns[size_t(Holder::Executing)] += 40'000'000;   // 0.4
    b.waits.acquire_ns[size_t(Holder::Other)] += 1'000'000;        // 0.01
    a.waits.pop_wait_ns = 5'000'000;
    b.waits.pop_wait_ns = 105'000'000;   // 1 ms a frame
    a.fence_idle_ns = 0;
    b.fence_idle_ns = 240'000'000;   // 2.4 ms a frame
    return {a, b};
}

bool has(const std::vector<std::string>& lines, const std::string& line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

}  // namespace

TEST_CASE("M18-D1: the census's window lines are per-frame differences of its two samples") {
    const auto [a, b] = two_samples();
    const std::vector<std::string> lines = host::census_window_lines("1681-1781", a, b);
    CHECK(has(lines, "thread census 1681-1781: 100 frames, 100 ticks, 20.00 ms a frame"));
    CHECK(has(lines, "thread census 1681-1781 xbe entry (0x40010003): 19.00 ms a frame on cpu 1, 4 cpu changes, "
                     "priority 160, cpus 0x0"));
    CHECK(has(lines, "thread census 1681-1781 main (render) (0x40010005): 17.00 ms a frame on cpu 2, 5 cpu changes, "
                     "priority 160, cpus 0x0"));
    CHECK(has(lines, "thread census 1681-1781 xbox thread (0x40010009): 0.50 ms a frame on cpu 2, 1 cpu changes, "
                     "priority 191, cpus 0x70000"));
    CHECK(has(lines, "thread census 1681-1781 cpu0: idle 1.00 ms a frame, 200 switches"));
    CHECK(has(lines, "thread census 1681-1781 cpu1: idle 0.50 ms a frame, 250 switches"));
    CHECK(has(lines, "thread census 1681-1781 cpu2: idle 10.00 ms a frame, 600 switches"));
    // Busy 4.85 s of CPU less 3.65 s our threads ran: 1.2 s, 12 ms a frame of work the process did not register.
    CHECK(has(lines, "thread census 1681-1781 other work: 12.00 ms a frame"));
    CHECK(has(lines, "thread census 1681-1781 waits: game acquire 0.64 (gpu fence 0.20, queued 0.03, executing 0.40, "
                     "other 0.01), render pop 1.00, render fence idle 2.40 ms a frame"));
}

TEST_CASE("M18-D1: a thread gone at the window's end is reported as exited, and one never measured as such") {
    auto [a, b] = two_samples();
    b.threads[0].has_stats = false;   // joined or deleted: sceKernelGetThreadInfo fails
    ThreadSample desktop;
    desktop.id = 7;
    desktop.name = "desktop thread";
    a.threads.push_back(desktop);
    b.threads.push_back(desktop);
    const std::vector<std::string> lines = host::census_window_lines("1681-1781", a, b);
    CHECK(has(lines, "thread census 1681-1781 xbe entry (0x40010003): exited during the window"));
    CHECK(has(lines, "thread census 1681-1781 desktop thread (0x7): no statistics on this platform"));
}

TEST_CASE("M18-D1: without CPU statistics or ticks the census still reports threads and waits") {
    auto [a, b] = two_samples();
    a.cpus.clear();
    b.cpus.clear();
    b.tick.reset();
    const std::vector<std::string> lines = host::census_window_lines("t1700-1800", a, b);
    CHECK(has(lines, "thread census t1700-1800: 100 frames, ? ticks, 20.00 ms a frame"));
    for (const std::string& line : lines) {
        CHECK(line.find(" cpu0:") == std::string::npos);
        CHECK(line.find("other work") == std::string::npos);
    }
}

TEST_CASE("M18-D1: CensusWindows samples only at window edges and logs a window when it closes") {
    host::CensusWindows census({host::MeasureWindow{false, 3, 5}, host::MeasureWindow{false, 100, 200}});
    int samples = 0;
    const auto sample = [&samples]() {
        ++samples;
        CensusSample s;
        s.now_ns = uint64_t(samples) * 1'000'000'000;
        return s;
    };
    std::vector<std::string> logged;
    for (uint64_t frame = 1; frame <= 10; ++frame) {
        const auto lines = census.on_frame(frame, std::nullopt, [&] {
            CensusSample s = sample();
            s.frame = frame;
            return s;
        });
        logged.insert(logged.end(), lines.begin(), lines.end());
    }
    CHECK(samples == 2);   // frame 3 (open) and frame 5 (close) only
    REQUIRE_FALSE(logged.empty());
    CHECK(logged.front() == "thread census 3-5: 2 frames, ? ticks, 500.00 ms a frame");
    CHECK(census.unfinished_lines() == std::vector<std::string>{"thread census 100-200: not reached"});
}

TEST_CASE("M18-D10: the thread log names each thread with statistics once, with its priority, CPUs and queue") {
    std::vector<host::ThreadSample> threads(3);
    threads[0].id = 0x40010003;
    threads[0].name = "xbox thread 0x00147FB4";
    threads[0].has_stats = true;
    threads[0].priority = 96;
    threads[0].affinity = 0x10000;
    threads[1].id = 0x40010005;
    threads[1].name = "SDL audio";
    threads[1].has_stats = true;
    threads[1].priority = 159;
    threads[1].affinity = 0x70000;
    threads[2].id = 0x40010007;
    threads[2].name = "gone";   // no statistics (exited, or a desktop): no line
    std::set<uint64_t> logged;
    const std::vector<std::string> first = host::thread_log_lines(threads, &logged);
    REQUIRE(first.size() == 2);
    CHECK(first[0] == "thread xbox thread 0x00147FB4: priority 96, cpus 0x00010000, queue individual");
    CHECK(first[1] == "thread SDL audio: priority 159, cpus 0x00070000, queue common");
    CHECK(host::thread_log_lines(threads, &logged).empty());   // each thread once at its start
    host::ThreadSample recorder;
    recorder.id = 0x40010009;
    recorder.name = "d3d recorder";
    recorder.has_stats = true;
    recorder.priority = 191;
    threads.push_back(recorder);
    const std::vector<std::string> later = host::thread_log_lines(threads, &logged);
    REQUIRE(later.size() == 1);
    CHECK(later[0] == "thread d3d recorder: priority 191, cpus 0x00000000, queue common");
    // In a census window every thread is logged again (no set).
    CHECK(host::thread_log_lines(threads, nullptr).size() == 3);
}
