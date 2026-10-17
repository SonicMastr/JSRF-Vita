// --render-stall and the frame_executed hook it rides on (docs/superpowers/notes/2026-10-17-arena-fragmentation.md).
#include <doctest/doctest.h>
#include <rhi/arena_stats.h>
#include <rhi/rhi.h>

#include <string>
#include <vector>

#include "cli.h"
#include "render_loop.h"
#include "render_stall.h"

namespace {

std::optional<host::Options> parse(std::vector<std::string> args, std::string& err) {
    std::vector<char*> argv;
    for (std::string& arg : args) argv.push_back(arg.data());
    return host::parse_cli(int(argv.size()), argv.data(), "bin", err);
}

struct Recorder {
    std::vector<std::string> lines;
    std::vector<uint32_t> sleeps;
    std::vector<std::string> heap_phases;
    host::RenderStallHooks hooks() {
        host::RenderStallHooks h;
        h.log = [this](const std::string& line) { lines.push_back(line); };
        h.sleep = [this](uint32_t ms) { sleeps.push_back(ms); };
        h.log_heap = [this](const char* phase) { heap_phases.push_back(phase); };
        return h;
    }
};

}  // namespace

TEST_CASE("--render-stall takes a frame and a delay") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "x.xbe", "--render-stall", "1329:9000"}, err);
    REQUIRE(o);
    REQUIRE(o->render_stall);
    CHECK(o->render_stall->frame == 1329);
    CHECK(o->render_stall->milliseconds == 9000);
    CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe"}, err)->render_stall);
}

TEST_CASE("--render-stall rejects a malformed value") {
    for (const char* bad : {"1329", "1329:", ":9000", "a:9000", "1329:0", "1329:600001", "1329:-5", ""}) {
        std::string err;
        CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe", "--render-stall", bad}, err));
        CHECK(err.find("--render-stall") != std::string::npos);
    }
    std::string err;
    CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe", "--render-stall"}, err));
}

TEST_CASE("the frame_executed hook stalls once, at the named frame, and reports the arena counters around it") {
    Recorder recorder;
    auto hook = host::make_frame_executed_hook(host::RenderStall{7, 250}, recorder.hooks());
    hook(6, 1'000'000);
    CHECK(recorder.sleeps.empty());
    CHECK(recorder.lines.empty());
    hook(7, 1'000'000);
    CHECK(recorder.sleeps == std::vector<uint32_t>{250});
    REQUIRE(recorder.lines.size() == 2);
    CHECK(recorder.lines[0].find("render stall begins at frame 7: rhi arena:") == 0);
    CHECK(recorder.lines[1].find("render stall ends at frame 7: rhi arena:") == 0);
    CHECK(recorder.heap_phases == std::vector<std::string>{"render stall begins", "render stall ends"});
    hook(7, 1'000'000);   // the frame number would have to come back; the stall happens once
    CHECK(recorder.sleeps.size() == 1);
}

TEST_CASE("the frame_executed hook reports a slow execute without sleeping") {
    Recorder recorder;
    auto hook = host::make_frame_executed_hook(std::nullopt, recorder.hooks());
    hook(1329, host::kSlowStepNs);   // not slower than the threshold
    CHECK(recorder.lines.empty());
    hook(1329, host::kSlowStepNs + 1);
    CHECK(recorder.sleeps.empty());
    REQUIRE(recorder.lines.size() == 1);
    CHECK(recorder.lines[0].find("slow execute ended at frame 1329: rhi arena:") == 0);
    CHECK(recorder.heap_phases == std::vector<std::string>{"slow execute ended"});
}

TEST_CASE("the render loop calls frame_executed with the frame number and the execute time") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    rhi::FrameList frame;
    frame.begin_frame(41);
    frame.begin_pass(rhi::Target::Backbuffer, {});
    frame.end_pass();
    frame.present();
    queue.push(std::move(frame));
    uint64_t now = 0;
    int pumps = 0;
    host::RenderLoopHooks hooks;
    hooks.pump_events = [&] { return pumps++ < 2; };
    hooks.poll_exit = [] { return std::optional<xkrnl::ExitReason>{}; };
    hooks.now_ns = [&] { return now += 1'000'000; };
    std::vector<std::pair<uint64_t, uint64_t>> seen;
    hooks.frame_executed = [&](uint64_t number, uint64_t ns) { seen.emplace_back(number, ns); };
    host::run_render_loop(*backend, queue, hooks, 0);
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].first == 41);
    CHECK(seen[0].second > 0);
}

TEST_CASE("the arena counters format as one log line") {
    rhi::ArenaStats s;
    s.allocations = 5;
    s.fresh_allocations = 3;
    s.populated_regrowths = 2;
    s.large_allocations = 4;
    s.largest_allocation = 12u << 20;
    s.largest_coexisting = 20u << 20;
    s.frames_pushed = 100;
    s.largest_frame_bytes = 8u << 20;
    s.largest_frame_draws = 1500;
    s.largest_draw_storage = 2u << 20;
    s.absorbed_frames = 9;
    s.absorbed_passes = 4;
    s.frames_over_reservation = 3;
    s.discarded_passes = 1;
    s.absorbed_bytes = 2048;
    s.discarded_bytes = 4096;
    CHECK(rhi::format_arena_stats(s) ==
          "rhi arena: 5 allocations (3 fresh, 2 regrowths of a populated arena, 4 of 1 MiB or more), largest 12288 KiB, largest old+new "
          "20480 KiB; 100 frames, largest 8192 KiB of arena and 1500 draws (draw vector up to 2048 KiB), 3 over their reservation; absorbed 9 frames: 4 target passes moved (2 KiB), 1 discarded for want of room (4 KiB)");
}

TEST_CASE("--recording-budget sets how many recordings the frame queue may allocate fresh") {
    std::string err;
    CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe"}, err)->recording_budget);   // the host's default applies
    auto three = parse({"jsrf", "--xbe", "x.xbe", "--recording-budget", "3"}, err);
    REQUIRE(three);
    REQUIRE(three->recording_budget);
    CHECK(*three->recording_budget == 3);
    auto none = parse({"jsrf", "--xbe", "x.xbe", "--recording-budget", "0"}, err);
    REQUIRE(none);
    CHECK(*none->recording_budget == 0);
    for (const char* bad : {"9", "-1", "x", ""}) {
        CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe", "--recording-budget", bad}, err));
        CHECK(err.find("--recording-budget") != std::string::npos);
    }
}

TEST_CASE("--recording-arena sets the fixed size of every recording's arena in MiB") {
    std::string err;
    CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe"}, err)->recording_arena_mib);   // the host's default applies
    auto eight = parse({"jsrf", "--xbe", "x.xbe", "--recording-arena", "8"}, err);
    REQUIRE(eight);
    REQUIRE(eight->recording_arena_mib);
    CHECK(*eight->recording_arena_mib == 8);
    auto off = parse({"jsrf", "--xbe", "x.xbe", "--recording-arena", "0"}, err);   // 0: recordings grow as they need
    REQUIRE(off);
    CHECK(*off->recording_arena_mib == 0);
    for (const char* bad : {"65", "-1", "x", "", "1.5"}) {
        CHECK_FALSE(parse({"jsrf", "--xbe", "x.xbe", "--recording-arena", bad}, err));
        CHECK(err.find("--recording-arena") != std::string::npos);
    }
}
