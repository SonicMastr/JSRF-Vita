// The scene signature (spec M18-D0, D10) on synthetic totals: per window, the mean draws and MiB of runs a frame over
// the game's own Swaps, and the last file opened before the window.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "scene_signature.h"

using host::SceneSample;

namespace {

SceneSample sample(uint64_t frames, uint64_t draws, uint64_t run_bytes, const char* file, bool discarded = false) {
    SceneSample s;
    s.totals.frames = frames;
    s.totals.draws = draws;
    s.totals.run_bytes = run_bytes;
    s.totals.discarded = discarded;
    s.file = file;
    return s;
}

}  // namespace

TEST_CASE("M18-D0: a window's signature is its draws and run MiB a Swap and the file opened before it") {
    // 100 Swaps, 7,190 draws and 117 MiB of runs: the garage talk's 71.9 draws and 1.17 MiB a frame (facts §1).
    const SceneSample first = sample(1700, 50'000, 3ull << 20, "\\??\\D:\\Media\\Stage\\stg00.dat");
    const SceneSample last = sample(1800, 57'190, (3ull << 20) + 117ull * (1u << 20), "\\??\\Z:\\later.dat");
    CHECK(host::scene_window_line("1681-2941", first, last) ==
          "scene 1681-2941: draws 71.9 a frame, runs 1.17 MiB a frame, file \\??\\D:\\Media\\Stage\\stg00.dat");
    // Discarded runs, and no file opened yet.
    CHECK(host::scene_window_line("t3600-4400", sample(10, 0, 0, ""), sample(20, 810, 0, "", true)) ==
          "scene t3600-4400: draws 81.0 a frame, runs discarded, file (none)");
}

TEST_CASE("M18-D0: SceneWindows samples at a window's edges only and reports windows never reached") {
    host::SceneWindows scenes({host::MeasureWindow{true, 100, 102}, host::MeasureWindow{false, 50, 60}});
    int samples = 0;
    std::vector<std::string> lines;
    for (uint64_t frame = 1; frame <= 10; ++frame) {
        const uint32_t tick = uint32_t(97 + frame);   // ticks 98..107
        const auto closed = scenes.on_frame(frame, tick, [&] {
            ++samples;
            return sample(frame, frame * 80, frame * 1'048'576, "\\??\\D:\\a.bin");
        });
        lines.insert(lines.end(), closed.begin(), closed.end());
    }
    CHECK(samples == 2);   // tick 100 (frame 3) opens, tick 102 (frame 5) closes
    REQUIRE(lines.size() == 1);
    CHECK(lines[0] == "scene t100-102: draws 80.0 a frame, runs 1.00 MiB a frame, file \\??\\D:\\a.bin");
    CHECK(scenes.unfinished_lines() == std::vector<std::string>{"scene 50-60: not reached"});
}
