// M18's instrument options (spec M18-D10): their parsing and refusals, on the PC path and on the PS Vita's (where an
// option may also come from ux0:data/jsrf/jsrf.cfg, read by the same option-file reader as --options).
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cli.h"
#include "rhi/rhi.h"

namespace {

struct ConfigFile {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("jsrf_m18_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cfg");
    explicit ConfigFile(const std::string& contents) {
        std::ofstream file(path, std::ios::binary);
        file << contents;
        REQUIRE(file.good());
    }
    ~ConfigFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

// The PC build's parser (vita = false) or the PS Vita build's (vita = true: gxm's availability, cli.h).
std::optional<host::Options> parse(std::vector<std::string> args, bool vita, std::string& err) {
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    return host::parse_cli_with_gxm(int(argv.size()), argv.data(), "bin", vita, err);
}

}  // namespace

TEST_CASE("M18-D10: --thread-census takes frame and tick windows on the PS Vita and is refused on a PC build") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--thread-census", "1681-2941,t3600-4400"}, true, err);
    REQUIRE_MESSAGE(o, err);
    REQUIRE(o->thread_census_windows.size() == 2);
    CHECK(o->thread_census_windows[0] == host::MeasureWindow{false, 1681, 2941});
    CHECK(o->thread_census_windows[1] == host::MeasureWindow{true, 3600, 4400});

    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-census", "1681-2941"}, false, err));
    CHECK(err == "--thread-census is PS Vita only");

    for (const char* bad : {"", "0-10", "10-5", "t", "1-2,,3-4"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-census", bad}, true, err));
        CHECK(err.find("--thread-census needs comma-separated windows") == 0);
    }
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-census"}, true, err));

    // The Vita reads it from jsrf.cfg as a valued option, and allows it in deterministic mode: it only reads.
    const ConfigFile cfg("--xbe d.xbe\n--thread-census 121-1111,1171-1441\n--deterministic\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_census_windows.size() == 2);
    const ConfigFile valueless("--xbe d.xbe\n--thread-census\n");
    CHECK_FALSE(parse({"jsrf", "--options", valueless.path.string()}, true, err));
    CHECK(err.find("needs a value") != std::string::npos);
}

TEST_CASE("M18-D10: --game-phase-timers is a normal-mode flag on both hosts, also in jsrf.cfg") {
    std::string err;
    for (const bool vita : {false, true}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe", "--game-phase-timers"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->game_phase_timers);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--game-phase-timers", "--deterministic"}, vita, err));
        CHECK(err == "--game-phase-timers needs normal mode (it installs the draw-tick hook; it cannot be combined with "
                     "--deterministic)");
    }
    const ConfigFile cfg("--xbe d.xbe\n--game-phase-timers\n");
    auto o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->game_phase_timers);
    const ConfigFile with_value("--xbe d.xbe\n--game-phase-timers on\n");
    CHECK_FALSE(parse({"jsrf", "--options", with_value.path.string()}, true, err));
    CHECK(err.find("takes no value") != std::string::npos);
}

TEST_CASE("M18-D10: --d3d-discard is a timing-run flag: refused with --deterministic, --probe-frames, --record-frames") {
    std::string err;
    for (const bool vita : {false, true}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-discard"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_discard);
        const std::string refusal = "--d3d-discard is for timing runs only; it cannot be combined with --deterministic, "
                                    "--probe-frames or --record-frames";
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-discard", "--deterministic"}, vita, err));
        CHECK(err == refusal);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-discard", "--probe-frames", "100"}, vita, err));
        CHECK(err == refusal);
    }
    // --record-frames needs --deterministic and its folder; with both given, --d3d-discard is still refused.
    const std::filesystem::path folder = std::filesystem::temp_directory_path();
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--record-frames", "1-10", "--record-dir",
                       folder.string(), "--d3d-discard"}, false, err));
    CHECK(err.find("--d3d-discard is for timing runs only") == 0);
    const ConfigFile cfg("--xbe d.xbe\n--d3d-discard\n--game-phase-timers\n");
    auto o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_discard);
    CHECK(o->game_phase_timers);
}

TEST_CASE("M18-D10: --scene-windows takes frame and tick windows on both hosts, in any mode, also from jsrf.cfg") {
    std::string err;
    for (const bool vita : {false, true}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe", "--scene-windows", "1681-2941,t3600-4400", "--deterministic"}, vita,
                       err);
        REQUIRE_MESSAGE(o, err);
        REQUIRE(o->scene_windows.size() == 2);
        CHECK(o->scene_windows[1] == host::MeasureWindow{true, 3600, 4400});
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--scene-windows", "5-1"}, vita, err));
        CHECK(err.find("--scene-windows needs comma-separated windows") == 0);
    }
    const ConfigFile cfg("--xbe d.xbe\n--scene-windows t5500-6500\n");
    auto o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->scene_windows == std::vector<host::MeasureWindow>{host::MeasureWindow{true, 5500, 6500}});
}

// The Vita's own entry (parse_vita_cli) reads ux0:data/jsrf/jsrf.cfg; a test passes its own file as the config.
TEST_CASE("M18-D10: the Vita entry reads M18's options from its configuration file") {
    const ConfigFile cfg("--game-phase-timers\n--d3d-discard\n--scene-windows 1681-2941,t3600-4400\n--catch-up 1\n");
    std::string err;
    const auto o = host::parse_vita_cli(0, nullptr, cfg.path, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->game_phase_timers);
    CHECK(o->d3d_discard);
    CHECK(o->scene_windows.size() == 2);
    CHECK(o->catch_up_ticks == 1u);
    // In normal mode only: the Vita's own --deterministic line refuses the timers as everywhere else.
    const ConfigFile deterministic("--game-phase-timers\n--deterministic\n");
    CHECK_FALSE(host::parse_vita_cli(0, nullptr, deterministic.path, err));
    CHECK(err.find("--game-phase-timers needs normal mode") == 0);
}

TEST_CASE("M18-D10: --frame-digest-log takes a file in a folder that exists, on both hosts, in deterministic runs only") {
    const std::filesystem::path folder = std::filesystem::temp_directory_path();
    const std::string file = (folder / "jsrf_digests.txt").string();
    std::string err;
    for (const bool vita : {false, true}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--frame-digest-log", file}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->frame_digest_log == std::filesystem::path(file));
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--frame-digest-log", file}, vita, err));
        CHECK(err == "--frame-digest-log needs --deterministic");
        const std::string missing = (folder / "jsrf_no_such_folder_m18" / "d.txt").string();
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--frame-digest-log", missing}, vita, err));
        CHECK(err == "--frame-digest-log: folder does not exist");
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--frame-digest-log"}, vita, err));
        CHECK(err == "--frame-digest-log needs a value");
    }
    // Not a hybrid-only option: jsrf-native records frames too.
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--frame-digest-log", file}, false, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->hybrid_only_options.empty());
    const ConfigFile cfg("--xbe d.xbe\n--deterministic\n--frame-digest-log " + file + "\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->frame_digest_log == std::filesystem::path(file));
}

TEST_CASE("M18-D4.5: --d3d-recorder takes inline, deferred or thread; deferred needs --deterministic") {
    std::string err;
    for (const bool vita : {false, true}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Inline);   // today's behaviour, by default (until T4's device A-B)
        o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder", "inline"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Inline);
        o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--d3d-recorder", "deferred"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Deferred);
        CHECK(o->hybrid_only_options.empty());   // both hosts
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder", "deferred"}, vita, err));
        CHECK(err == "--d3d-recorder deferred needs --deterministic");
        for (const char* bad : {"threads", "", "Inline"}) {
            CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder", bad}, vita, err));
            CHECK(err == "--d3d-recorder needs inline, deferred or thread");
        }
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder"}, vita, err));
        CHECK(err == "--d3d-recorder needs inline, deferred or thread");
    }
}

TEST_CASE("M18-D4.5: --d3d-recorder thread runs anywhere on a desktop, and on the Vita needs --thread-layout m18") {
    std::string err;
    // A desktop: in any mode, deterministic included (the recorder needs no run token).
    for (const bool deterministic : {false, true}) {
        std::vector<std::string> args = {"jsrf", "--xbe", "d.xbe", "--d3d-recorder", "thread"};
        if (deterministic) args.push_back("--deterministic");
        auto o = parse(args, false, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
    }
    // The Vita does not time-slice equal priorities, and at the default layout CRI's ADX server runs at 191, the
    // recorder's (spec M18-D4.5). m18 is the Vita's layout unless --thread-layout default names the old one.
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder", "thread", "--thread-layout", "default"}, true, err));
    CHECK(err == "--d3d-recorder thread needs --thread-layout m18 on the PS Vita");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "default", "--d3d-recorder", "thread"}, true, err));
    CHECK(err == "--d3d-recorder thread needs --thread-layout m18 on the PS Vita");
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder", "thread", "--thread-layout", "m18"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
    o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-recorder", "thread"}, true, err);   // the Vita's default layout
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
    const ConfigFile cfg("--xbe d.xbe\n--thread-layout m18\n--d3d-recorder thread\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
}

TEST_CASE("M18-D10: --d3d-ring takes a power of two from 64 to 16384 KiB") {
    std::string err;
    for (const bool vita : {false, true}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_ring_kib == 0);   // the platform's default
        for (const uint32_t kib : {64u, 256u, 1024u, 16384u}) {
            o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-ring", std::to_string(kib)}, vita, err);
            REQUIRE_MESSAGE(o, err);
            CHECK(o->d3d_ring_kib == kib);
        }
        for (const char* bad : {"32", "32768", "100", "0", "-64", "abc", ""}) {
            CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-ring", bad}, vita, err));
            CHECK(err == "--d3d-ring needs a power of two from 64 to 16384 (KiB)");
        }
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-ring"}, vita, err));
        CHECK(err == "--d3d-ring needs a power of two from 64 to 16384 (KiB)");
    }
}

TEST_CASE("M18-D4.2: --d3d-copy takes prefetch or plain, plain by default, also from jsrf.cfg") {
    std::string err;
    for (const bool vita : {false, true}) {
        // Plain since the devkit's front-cost series (spec M18-D4.10): the NEON prefetching copy lost 6% in heavy.
        auto o = parse({"jsrf", "--xbe", "d.xbe"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_copy == host::D3dCopy::Plain);
        o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-copy", "plain"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_copy == host::D3dCopy::Plain);
        o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-copy", "prefetch"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_copy == host::D3dCopy::Prefetch);
        for (const char* bad : {"memcpy", "", "PLAIN"}) {
            CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-copy", bad}, vita, err));
            CHECK(err == "--d3d-copy needs prefetch or plain");
        }
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-copy"}, vita, err));
        CHECK(err == "--d3d-copy needs prefetch or plain");
    }
    const ConfigFile cfg("--xbe d.xbe\n--d3d-copy prefetch\n");
    const auto o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_copy == host::D3dCopy::Prefetch);
}

TEST_CASE("M18-D5: --thread-layout takes default or m18 on the PS Vita and is refused on a PC build") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "m18"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::M18);
    o = parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "default"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::Default);
    for (const char* bad : {"", "M18", "m17", "none"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", bad}, true, err));
        CHECK(err == "--thread-layout needs default or m18");
    }
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-layout"}, true, err));
    CHECK(err == "--thread-layout needs default or m18");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "m18"}, false, err));
    CHECK(err == "--thread-layout is PS Vita only");
    // The Vita reads it from jsrf.cfg as a valued option.
    const ConfigFile cfg("--xbe d.xbe\n--thread-layout m18\n--game-cpu 1\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::M18);
    CHECK(o->game_cpu == 1);
}

TEST_CASE("M18-D5: --game-cpu takes 0 or 1 and needs --thread-layout m18") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "m18", "--game-cpu", "1"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->game_cpu == 1);
    o = parse({"jsrf", "--xbe", "d.xbe", "--game-cpu", "0", "--thread-layout", "m18"}, true, err);   // either order
    REQUIRE_MESSAGE(o, err);
    CHECK(o->game_cpu == 0);
    for (const char* bad : {"", "2", "-1", "x"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "m18", "--game-cpu", bad}, true, err));
        CHECK(err == "--game-cpu needs 0 or 1");
    }
    o = parse({"jsrf", "--xbe", "d.xbe", "--game-cpu", "0"}, true, err);   // m18 is the Vita's default layout
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::M18);
    CHECK(o->game_cpu == 0);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "default", "--game-cpu", "1"}, true, err));
    CHECK(err == "--game-cpu needs --thread-layout m18");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--game-cpu", "1", "--thread-layout", "default"}, true, err));
    CHECK(err == "--game-cpu needs --thread-layout m18");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--game-cpu", "1"}, false, err));
    CHECK(err == "--game-cpu is PS Vita only");
}

TEST_CASE("M18-D10: the PS Vita runs the m18 layout with the game on CPU1 unless told otherwise (plan Task T3.8)") {
    std::string err;
    // T3.8's device session kept the layout (rules 2 and 5 against the old one) and chose CPU1 for the game thread:
    // docs/superpowers/notes/2026-10-19-m18-t3-device.md.
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::M18);
    CHECK(o->game_cpu == 1);
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic"}, true, err);   // placement only: any mode
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::M18);
    o = parse({"jsrf", "--xbe", "d.xbe", "--thread-layout", "default"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::Default);
    // The same defaults when the options come from the Vita's jsrf.cfg.
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::M18);
    CHECK(o->game_cpu == 1);
    // A desktop places no thread: its layout stays the old one.
    o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->thread_layout == host::ThreadLayout::Default);
}

TEST_CASE("M18-D4.5, D10: the PS Vita runs the recorder thread with a GPU-vertex renderer under m18 (plan Task T4.6)") {
    std::string err;
    // T4.6's device A-B kept the thread against inline in garage free roam (docs/superpowers/notes/
    // 2026-10-19-m18-t4-device.md): the default with gxm, or with gles2 and --gpu-vertices, under the m18 layout.
    for (const std::vector<std::string>& renderer :
         {std::vector<std::string>{"--renderer", "gxm"}, std::vector<std::string>{"--renderer", "gles2", "--gpu-vertices"}}) {
        std::vector<std::string> args = {"jsrf", "--xbe", "d.xbe"};
        args.insert(args.end(), renderer.begin(), renderer.end());
        auto o = parse(args, true, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
        // Any mode: the recorder runs no guest code and reads no guest memory.
        args.push_back("--deterministic");
        o = parse(args, true, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
    }
    // CPU vertex programs (gles2 without --gpu-vertices, the Vita's default renderer; or null): VertexWorkers would
    // compete for the game thread's core, so inline stays.
    for (const char* renderer : {"gles2", "null"}) {
        auto o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", renderer}, true, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_recorder == host::D3dRecorder::Inline);
    }
    // The old layout keeps inline, and a named mode wins.
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--thread-layout", "default"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Inline);
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--d3d-recorder", "inline"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Inline);
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--deterministic", "--d3d-recorder", "deferred"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Deferred);
    // From the Vita's jsrf.cfg, as the device runs take it.
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n--gxm-strict-bank\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Thread);
    // A desktop keeps inline whatever its renderer.
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gpu-vertices"}, false, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_recorder == host::D3dRecorder::Inline);
}

TEST_CASE("M18-D5: --recorder-cpu takes any or a CPU from 0 to 3, PS Vita only, with m18 and the recorder thread") {
    std::string err;
    // The Vita's defaults with gxm: m18 and the recorder thread, which may run on any CPU.
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->recorder_cpu == -1);
    for (int cpu = 0; cpu < 4; ++cpu) {
        const std::string value = std::to_string(cpu);
        o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--recorder-cpu", value}, true, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->recorder_cpu == cpu);
    }
    o = parse({"jsrf", "--xbe", "d.xbe", "--recorder-cpu", "any", "--renderer", "gxm"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->recorder_cpu == -1);
    for (const char* bad : {"", "4", "-1", "x", "3x"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--recorder-cpu", bad}, true, err));
        CHECK(err == "--recorder-cpu needs any or a CPU from 0 to 3");
    }
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--recorder-cpu", "3"}, false, err));
    CHECK(err == "--recorder-cpu is PS Vita only");
    // A pinned recorder needs the recorder thread, and so the m18 layout.
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--d3d-recorder", "inline", "--recorder-cpu", "3"},
                      true, err));
    CHECK(err == "--recorder-cpu needs --d3d-recorder thread");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--thread-layout", "default", "--recorder-cpu", "2"},
                      true, err));
    CHECK(err == "--recorder-cpu needs --d3d-recorder thread");
    // `any` asks for nothing, so it is accepted wherever the option is.
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--d3d-recorder", "inline", "--recorder-cpu", "any"}, true,
              err);
    REQUIRE_MESSAGE(o, err);
    // From the Vita's jsrf.cfg, as the device runs take it.
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n--recorder-cpu 3\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->recorder_cpu == 3);
}

TEST_CASE("M18-D4.11: --d3d-resident takes on or off; on by default with gxm on the PS Vita; gxm or null only") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->d3d_resident);
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--d3d-resident", "off"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK_FALSE(o->d3d_resident);
    // Off by default with any other renderer, and on any desktop.
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "null"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK_FALSE(o->d3d_resident);
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--d3d-resident", "on"}, false, err);
    REQUIRE_MESSAGE(o, err);   // the PC's identity runs and tests use the null renderer
    CHECK(o->d3d_resident);
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--d3d-resident", "on", "--deterministic"}, false, err);
    REQUIRE_MESSAGE(o, err);
    for (const char* bad : {"", "yes", "1"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "null", "--d3d-resident", bad}, false, err));
        CHECK(err == "--d3d-resident needs on or off");
    }
    // The GLES2 and SDL GPU backends bind offsets into one uploaded arena and cannot read resident runs.
    for (const char* renderer : {"gles2", "sdlgpu"}) {
        INFO(renderer);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", renderer, "--d3d-resident", "on"}, false, err));
        CHECK(err == "--d3d-resident on needs --renderer gxm or null");
    }
    // From the Vita's jsrf.cfg.
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n--d3d-resident off\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK_FALSE(o->d3d_resident);
}

TEST_CASE("M18-D4.13: --gxm-resident-mirror=off and --gxm-gpu-live come from jsrf.cfg as the Vita reads them") {
    // The device run of 2026-10-19 put "--gxm-resident-mirror=off" in jsrf.cfg and the option file's reader took it for
    // an option with a separate value ("needs a value"): every lever must be in the reader's on/off list.
    std::string err;
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n--gxm-resident-mirror=off\n--gxm-gpu-live 1\n"
                         "--gxm-scope-windows 1171-1441\n");
    auto o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK_FALSE(o->gxm_resident_mirror);
    CHECK(o->gxm_gpu_live == 1);
    const ConfigFile bare("--xbe d.xbe\n--renderer gxm\n--gxm-resident-mirror\n");
    CHECK_FALSE(parse({"jsrf", "--options", bare.path.string()}, true, err));
    CHECK(err.find("--gxm-resident-mirror needs =on or =off") != std::string::npos);
}

TEST_CASE("M27-D2: --gxm-native-vertex-math is on by default, and =off comes from jsrf.cfg as the Vita reads it") {
    // The user made the native lowering the default on 2026-11-06 (spec M27-D2). The device run s109 put
    // "--gxm-native-vertex-math=on" in jsrf.cfg and the reader took it for an option with a separate value, as it had
    // --gxm-resident-mirror (above).
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->gxm_native_vertex_math);
    CHECK(rhi::GpuOptions{}.gxm_native_vertex_math);
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n--gxm-native-vertex-math=off\n--gxm-gpu-live 1\n"
                         "--gxm-scope-windows 1171-1441\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK_FALSE(o->gxm_native_vertex_math);
    const ConfigFile bare("--xbe d.xbe\n--renderer gxm\n--gxm-native-vertex-math\n");
    CHECK_FALSE(parse({"jsrf", "--options", bare.path.string()}, true, err));
    CHECK(err.find("--gxm-native-vertex-math needs =on or =off") != std::string::npos);
}

TEST_CASE("M19-D1: --draw-thread takes off, serial or overlap (normal mode only); anything else is refused") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE(o);
    CHECK(o->draw_thread == host::DrawThread::Off);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "serial"}, false, err);
    REQUIRE(o);
    CHECK(o->draw_thread == host::DrawThread::Serial);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "off"}, true, err);
    REQUIRE(o);
    CHECK(o->draw_thread == host::DrawThread::Off);
    // Serial is exact (the worker impersonates the game thread), so it is allowed with --deterministic.
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--draw-thread", "serial"}, false, err);
    REQUIRE(o);
    CHECK(o->draw_thread == host::DrawThread::Serial);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap"}, true, err);
    REQUIRE(o);
    CHECK(o->draw_thread == host::DrawThread::Overlap);
    // --ab and --record-frames need --deterministic, so this one refusal covers all three (spec M19-D1).
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--draw-thread", "overlap"}, true, err));
    CHECK(err == "--draw-thread overlap needs normal mode (it cannot be combined with --deterministic)");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "on"}, false, err));
    CHECK(err == "--draw-thread needs off, serial or overlap");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--draw-thread"}, false, err));
    CHECK(err == "--draw-thread needs off, serial or overlap");
    // From the Vita's options file too.
    const ConfigFile cfg("--xbe d.xbe\n--draw-thread serial\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE(o);
    CHECK(o->draw_thread == host::DrawThread::Serial);
}

TEST_CASE("M19-D11: --overlap-tick-budget takes milliseconds and needs --overlap-skip-draw on") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-skip-draw", "on"}, true, err);
    REQUIRE(o);
    CHECK(o->overlap_tick_budget_ms == -1);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-skip-draw", "on", "--overlap-tick-budget", "0"}, true, err);
    REQUIRE(o);
    CHECK(o->overlap_tick_budget_ms == 0);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-skip-draw", "on", "--overlap-tick-budget", "80"}, true, err);
    REQUIRE(o);
    CHECK(o->overlap_tick_budget_ms == 80);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-tick-budget", "80"}, true, err));
    CHECK(err == "--overlap-tick-budget needs --overlap-skip-draw on");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-skip-draw", "on", "--overlap-tick-budget", "x"}, true, err));
}

TEST_CASE("M19-D5: --overlap-skip-draw takes on or off and needs --draw-thread overlap") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE(o);
    CHECK_FALSE(o->overlap_skip_draw);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-skip-draw", "on"}, true, err);
    REQUIRE(o);
    CHECK(o->overlap_skip_draw);
    o = parse({"jsrf", "--xbe", "d.xbe", "--overlap-skip-draw", "off"}, true, err);
    REQUIRE(o);
    CHECK_FALSE(o->overlap_skip_draw);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--overlap-skip-draw", "on"}, true, err));
    CHECK(err == "--overlap-skip-draw on needs --draw-thread overlap");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--overlap-skip-draw", "yes"}, true, err));
    CHECK(err == "--overlap-skip-draw needs on or off");
}

TEST_CASE("M19-D8: --overlap-copies takes on or off, off by default") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE(o);
    CHECK_FALSE(o->overlap_copies);
    o = parse({"jsrf", "--xbe", "d.xbe", "--draw-thread", "overlap", "--overlap-copies", "on"}, true, err);
    REQUIRE(o);
    CHECK(o->overlap_copies);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--overlap-copies", "maybe"}, true, err));
    CHECK(err == "--overlap-copies needs on or off");
}

TEST_CASE("M18-D5, the CPU3 amendment: --cpu3 takes auto, on or off, PS Vita only, with m18; auto by default") {
    std::string err;
    // The Vita's default under m18: use CPU3 when the kernel allows it.
    auto o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->cpu3 == host::Cpu3::Auto);
    CHECK_FALSE(o->cpu3_in_use);   // nothing is used until resolve_cpu3 has asked the kernel
    const std::pair<const char*, host::Cpu3> values[] = {
        {"auto", host::Cpu3::Auto}, {"on", host::Cpu3::On}, {"off", host::Cpu3::Off}};
    for (const auto& [value, choice] : values) {
        INFO(value);
        o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--cpu3", value}, true, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->cpu3 == choice);
    }
    for (const char* bad : {"", "3", "yes", "On"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--cpu3", bad}, true, err));
        CHECK(err == "--cpu3 needs auto, on or off");
    }
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--cpu3", "auto"}, false, err));
    CHECK(err == "--cpu3 is PS Vita only");
    // A desktop never places threads, so its choice is off.
    o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->cpu3 == host::Cpu3::Off);
    // The default layout places nothing: it takes no CPU3, and asking for one is refused, given before or after it.
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--thread-layout", "default"}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->cpu3 == host::Cpu3::Off);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--cpu3", "on", "--thread-layout", "default"},
                      true, err));
    CHECK(err == "--cpu3 needs --thread-layout m18");
    o = parse({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--thread-layout", "default", "--cpu3", "off"}, true, err);
    REQUIRE_MESSAGE(o, err);
    // From the Vita's jsrf.cfg, as the device runs take it.
    const ConfigFile cfg("--xbe d.xbe\n--renderer gxm\n--cpu3 off\n");
    o = parse({"jsrf", "--options", cfg.path.string()}, true, err);
    REQUIRE_MESSAGE(o, err);
    CHECK(o->cpu3 == host::Cpu3::Off);
}

TEST_CASE("M18-D5, the CPU3 amendment: resolve_cpu3 uses CPU3 only where the kernel allows it, and on requires it") {
    std::string err;
    host::Options o;
    for (const bool allowed : {false, true}) {
        INFO("kernel allows CPU3: " << allowed);
        o.cpu3 = host::Cpu3::Off;
        o.cpu3_in_use = true;
        CHECK(host::resolve_cpu3(o, allowed, err));
        CHECK_FALSE(o.cpu3_in_use);
        o.cpu3 = host::Cpu3::Auto;
        CHECK(host::resolve_cpu3(o, allowed, err));
        CHECK(o.cpu3_in_use == allowed);
    }
    o.cpu3 = host::Cpu3::On;
    CHECK(host::resolve_cpu3(o, true, err));
    CHECK(o.cpu3_in_use);
    CHECK_FALSE(host::resolve_cpu3(o, false, err));
    CHECK_FALSE(o.cpu3_in_use);
    CHECK(err == "--cpu3 on: the kernel does not let this application run a thread on CPU3 (a plugin such as CapUnlocker "
                 "lifts its affinity check)");
}

TEST_CASE("M24-D0: --d3d-change-census takes one inclusive frame range on both hosts") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE_MESSAGE(o, err);
    CHECK_FALSE(o->d3d_change_census);
    for (const bool vita : {false, true}) {
        o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-change-census", "1171-1441"}, vita, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->d3d_change_census);
        CHECK(o->d3d_change_census_first == 1171);
        CHECK(o->d3d_change_census_last == 1441);
    }
    for (const char* bad : {"", "x", "1171", "1171-1441,1500-1600"}) {
        INFO(bad);
        CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-change-census", bad}, false, err));
        CHECK(err == "--d3d-change-census needs one inclusive frame range, such as 1171-1441");
    }
}

TEST_CASE("M25-D3: --split-updates takes on (deterministic mode only) or off (the default), not with the overlap") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE(o);
    CHECK_FALSE(o->split_updates);
    // Spec M25 ruling R10: concurrently the split class races on a shared object (s93), so normal mode refuses it.
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--split-updates", "on"}, false, err));
    CHECK(err == "--split-updates on needs --deterministic: in normal mode the split class's tasks race on a shared "
                 "object (spec M25 R10)");
    o = parse({"jsrf", "--xbe", "d.xbe", "--split-updates", "off"}, false, err);
    REQUIRE(o);
    CHECK_FALSE(o->split_updates);
    // Spec M25-D4: deterministic mode runs both halves on the game thread, in order, so the split is exact there.
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--split-updates", "on"}, false, err);
    REQUIRE(o);
    CHECK(o->split_updates);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--split-updates", "yes"}, false, err));
    CHECK(err == "--split-updates needs on or off");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--split-updates"}, false, err));
    CHECK(err == "--split-updates needs on or off");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--split-updates", "on", "--draw-thread", "overlap"}, true, err));
    CHECK(err == "--split-updates on cannot be combined with --draw-thread overlap");
}

TEST_CASE("M26-D1: --d3d-front takes inline, deferred (deterministic only) or thread") {
    std::string err;
    auto o = parse({"jsrf", "--xbe", "d.xbe"}, false, err);
    REQUIRE(o);
    CHECK(o->d3d_front == host::D3dFront::Inline);
    o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-front", "thread"}, false, err);
    REQUIRE(o);
    CHECK(o->d3d_front == host::D3dFront::Thread);
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--d3d-front", "deferred"}, false, err);
    REQUIRE(o);
    CHECK(o->d3d_front == host::D3dFront::Deferred);
    o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-front", "inline"}, false, err);
    REQUIRE(o);
    CHECK(o->d3d_front == host::D3dFront::Inline);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-front", "on"}, false, err));
    CHECK(err == "--d3d-front needs inline, deferred or thread");
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-front", "deferred"}, false, err));
    CHECK(err == "--d3d-front deferred needs --deterministic");
    // The race test: thread with --deterministic must leave inline's frames.
    o = parse({"jsrf", "--xbe", "d.xbe", "--deterministic", "--d3d-front", "thread"}, false, err);
    REQUIRE(o);
    CHECK(o->d3d_front == host::D3dFront::Thread);
    CHECK_FALSE(parse({"jsrf", "--xbe", "d.xbe", "--d3d-front", "thread", "--draw-thread", "serial"}, true, err));
    CHECK(err == "--d3d-front thread combines with --draw-thread overlap only (serial: the game thread waits for the "
                 "draw anyway)");
    // Spec M26 with M19: the front on its own core beside the overlapped draw thread, which produces the log while a job
    // runs (the front owner moves at each post and join).
    o = parse({"jsrf", "--xbe", "d.xbe", "--d3d-front", "thread", "--draw-thread", "overlap"}, true, err);
    REQUIRE(o);
    CHECK(o->d3d_front == host::D3dFront::Thread);
    CHECK(o->draw_thread == host::DrawThread::Overlap);
}
