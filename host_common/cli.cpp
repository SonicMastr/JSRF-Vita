#include "cli.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string_view>

#include "frame_recorder.h"
#include "gxm_identities.h"
#include "platform.h"

namespace host {

namespace {

// "1500,2700,3000" -> {1500, 2700, 3000}: decimal frame numbers separated by single commas, nothing else.
bool parse_frame_list(const std::string& text, std::vector<uint64_t>& frames) {
    frames.clear();
    size_t start = 0;
    for (;;) {
        const size_t comma = text.find(',', start);
        const std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (item.empty() || item.find_first_not_of("0123456789") != std::string::npos) return false;
        frames.push_back(std::strtoull(item.c_str(), nullptr, 10));
        if (comma == std::string::npos) return true;
        start = comma + 1;
    }
}

// "121-1111,1171-1441" -> {{121, 1111}, {1171, 1441}}: inclusive frame ranges, each two decimal numbers joined by one
// dash, the first from frame 1 and no later than the second; separated by single commas, at most 64 (--rhi-census-windows).
bool parse_frame_ranges(const std::string& text, std::vector<std::pair<uint64_t, uint64_t>>& ranges) {
    ranges.clear();
    size_t start = 0;
    for (;;) {
        const size_t comma = text.find(',', start);
        const std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        const size_t dash = item.find('-');
        if (dash == std::string::npos) return false;
        const std::string first_text = item.substr(0, dash), last_text = item.substr(dash + 1);
        const auto whole = [](const std::string& number) {
            return !number.empty() && number.size() <= 18 && number.find_first_not_of("0123456789") == std::string::npos;
        };
        if (!whole(first_text) || !whole(last_text)) return false;
        const uint64_t first = std::strtoull(first_text.c_str(), nullptr, 10);
        const uint64_t last = std::strtoull(last_text.c_str(), nullptr, 10);
        if (first < 1 || last < first || ranges.size() == 64) return false;
        ranges.emplace_back(first, last);
        if (comma == std::string::npos) return true;
        start = comma + 1;
    }
}

// "rng_seed,rng_next_unit" -> {"rng_seed", "rng_next_unit"}: names separated by single commas, none empty.
bool parse_name_list(const std::string& text, std::vector<std::string>& names) {
    names.clear();
    size_t start = 0;
    for (;;) {
        const size_t comma = text.find(',', start);
        const std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (item.empty()) return false;
        names.push_back(item);
        if (comma == std::string::npos) return true;
        start = comma + 1;
    }
}

// The game thread's CPU on the PS Vita when --game-cpu is not given (spec M18-D5, D10): plan Task T3.8 measured the
// m18 layout with the game on CPU0 and on CPU1, and CPU1 had the better garage free-roam median.
constexpr int kVitaGameCpu = 1;

// The options only the hybrid host has: they patch or run the original x86 code (spec M14-D9, Options), or only its
// boot wires them (the draw-tick developer options, spec M16-D12).
constexpr std::string_view kHybridOnlyOptions[] = {"--check-layout",  "--ab",          "--ab-every",
                                                   "--stack-scrub",   "--recompiled",  "--skip-draw-every",
                                                   "--tick-hash-log", "--tick-dump"};

// The options that take =on or =off in their own token (spec M17-D22): the four gxm levers (M17-D12 levers 1-4),
// --cache-opaque-scan (lever 5), --gxm-resident-mirror (M18-D4.13), --gxm-validate (M22-D1) and
// --gxm-native-vertex-math (M27-D2). The value is part of the token, so none of them has a separate value argument; a
// lever missing here is read from an option file as one that needs a value.
constexpr std::string_view kOnOffOptions[] = {"--gxm-quantize-lod-bias", "--gxm-half-chains", "--gxm-drop-depth-store",
                                              "--gxm-alpha-one-targets", "--cache-opaque-scan", "--gxm-resident-mirror",
                                              "--gxm-validate", "--gxm-native-vertex-math"};

// "--gxm-half-chains=on" -> "--gxm-half-chains": the option's name, without a =value.
std::string_view option_name(std::string_view option) { return option.substr(0, option.find('=')); }

bool on_off_option(std::string_view name) {
    for (std::string_view on_off : kOnOffOptions)
        if (name == on_off) return true;
    return false;
}

// The shared parser's options with no value. File lines and argv expansion must agree on their shape (M15-D2). An
// on/off option counts, with or without its =value, so that a bare lever never takes the next argument for a value
// and is reported as "needs =on or =off" instead.
bool flag_option(std::string_view option) {
    constexpr std::string_view flags[] = {"--check-layout", "--hidden-window", "--deterministic", "--unpaced",
                                          "--mute", "--stack-scrub", "--gpu-vertices", "--stock-clocks",
                                          "--gxm-strict-bank", "--gxm-gles2-compat", "--game-phase-timers",
                                          "--d3d-discard", "--keep-every-frame", "--replay-describe"};
    for (std::string_view flag : flags)
        if (option == flag) return true;
    return on_off_option(option_name(option));
}

// `token` is `name` followed by exactly "=on" or "=off". Anything else (no value, an empty or other value, upper
// case) leaves `value` unchanged and returns false.
bool parse_on_off(std::string_view token, std::string_view name, bool& value) {
    const std::string_view suffix = token.substr(name.size());
    if (suffix == "=on") { value = true; return true; }
    if (suffix == "=off") { value = false; return true; }
    return false;
}

// A whole decimal number from `low` to `high`, nothing else.
bool parse_bounded(const std::string& text, uint32_t low, uint32_t high, uint32_t& value) {
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos) return false;
    const unsigned long long number = std::strtoull(text.c_str(), nullptr, 10);
    if (number < low || number > high) return false;
    value = uint32_t(number);
    return true;
}

// A whole decimal number that fits 64 bits, nothing else: no sign, no space, no hex, no fraction.
bool parse_u64(const std::string& text, uint64_t& value) {
    if (text.empty()) return false;
    uint64_t result = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const uint64_t digit = uint64_t(c - '0');
        if (result > (UINT64_MAX - digit) / 10) return false;   // would not fit in 64 bits
        result = result * 10 + digit;
    }
    value = result;
    return true;
}

// Adds `option` to `named` if it is hybrid-only and not named yet.
void note_hybrid_only(std::string_view option, std::vector<std::string>& named) {
    for (const std::string_view hybrid_only : kHybridOnlyOptions) {
        if (option != hybrid_only) continue;
        for (const std::string& n : named)
            if (n == option) return;
        named.emplace_back(option);
        return;
    }
}

}  // namespace

bool resolve_cpu3(Options& o, bool kernel_allows_cpu3, std::string& err) {
    o.cpu3_in_use = false;
    if (o.cpu3 == Cpu3::Off) return true;
    if (o.cpu3 == Cpu3::On && !kernel_allows_cpu3) {
        err = "--cpu3 on: the kernel does not let this application run a thread on CPU3 (a plugin such as CapUnlocker "
              "lifts its affinity check)";
        return false;
    }
    o.cpu3_in_use = kernel_allows_cpu3;
    return true;
}

bool headroom_block_size(uint64_t bytes, uint64_t largest_size, size_t& size) {
    if (bytes > largest_size) return false;
    size = size_t(bytes);
    return true;
}

const char* const kUsage =
    "usage: jsrf [--options <file>] --xbe <default.xbe> [--data <dir>] [--userdata <dir>] [--log <file>] [--symbols <dir>] [--hidden-window] [--run-for <seconds>]\n"
    "            [--probe-frames <n>[,<n>...]] [--probe-dir <folder>] [--input-script <file>] [--record <file>]\n"
    "            [--deterministic [--unpaced] [--keep-every-frame]] [--hash-log <file>] [--hash-compare <file>]\n"
    "            [--poke <addr>=<dword>@<frame> | *<pointer>+<offset>=<dword>@<frame>] [--dump-frame <n> --dump-dir <folder>]\n"
    "            [--mute] [--audio-dump <file>] [--replacements <file>|none] [--ab <name>[,<name>...] [--ab-every <n>]]\n"
    "            [--stack-scrub] [--recompiled all|<name>[,<name>...]] [--renderer sdlgpu|gles2|null] [--gpu-vertices]\n"
    "            [--rhi-census <private-report.json> (requires --renderer null)]\n"
    "            [--rhi-census-windows <first>-<last>[,<first>-<last>...] (requires --rhi-census)] [--stock-clocks]\n"
    "            [--shader-identities <folder> (requires --renderer gles2)]\n"
    "            [--renderer gxm (PS Vita only) [--gxm-strict-bank] [--gxm-gles2-compat] [--gxm-bank <path>] [--gxm-miss-file <path>]\n"
    "             [--gxm-quantize-lod-bias=on|off] [--gxm-half-chains=on|off] [--gxm-drop-depth-store=on|off]\n"
    "             [--gxm-alpha-one-targets=on|off] [--gxm-display-queue <3|4>]\n"
    "             [--gxm-scope-windows <first>-<last>[,<first>-<last>...]] [--gxm-gpu-live <0-3>] [--gxm-resident-mirror=on|off]\n"
    "             [--gxm-validate=on|off] [--gxm-native-vertex-math=on|off]]\n"
    "            [--gxm-headroom-bytes <n> (Vita native host, any renderer)] [--cache-opaque-scan=on|off (--renderer gles2 or gxm)]\n"
    "            [--gxm-identities <folder> (requires --renderer null; writes game data, keep it outside the repository)]\n"
    "            [--render-stall <frame>:<milliseconds>] [--recording-budget <0-8>] [--recording-arena <MiB>] (jsrf-native only)\n"
    "            [--record-frames <first>-<last> --record-dir <folder> (needs --deterministic; writes game data, keep it outside the repository)]\n"
    "            [--draw-thread off|serial|overlap (jsrf-native only; spec M19: the turn's draw on its own thread)]\n"
    "            [--overlap-page-census <file> [--overlap-page-census-frames <first>-<last>] (jsrf-native only, needs --draw-thread serial|overlap\n"
    "             and a JSRF_RECOMP_TRACK_LOADS build; spec M19-D6: writes game data, keep it outside the repository)]\n"
    "            [--overlap-copies on|off (with --draw-thread overlap: the post's copies of the objects and poses the draw reads; spec M19-D8)]\n"
    "            [--overlap-skip-draw on|off (with --draw-thread overlap and --catch-up above 1; spec M19-D5)]\n"
    "            [--overlap-tick-budget <ms> (with --overlap-skip-draw on: the frame budget a tick beside a job is held to, 33 by default, 0 for none; spec M19-D11)]\n"
    "            [--split-updates on|off (jsrf-native only, on needs --deterministic; spec M25: a run of update tasks over\n"
    "             two cores, withdrawn from normal mode by ruling R10)]\n"
    "            [--d3d-front inline|deferred|thread (jsrf-native only; spec M26: the D3D front on its own core; deferred needs\n"
    "             --deterministic; thread with it is the race test)]\n"
    "            [--replay-dir <folder> (jsrf-native only; replays recorded frames under --renderer, needs no --xbe)\n"
    "             [--replay-draws <n>[,<n>...]] [--replay-describe]]\n"
    "            [--catch-up <1-4>] [--skip-draw-every <n>] [--tick-hash-log <file>] [--tick-dump <tick> --dump-dir <folder>]\n"
    "            [--thread-census <first>-<last>|t<first>-<last>[,...] (PS Vita only)] [--game-phase-timers (normal mode)]\n"
    "            [--d3d-discard (timing runs only)] [--scene-windows <first>-<last>|t<first>-<last>[,...]]\n"
    "            [--frame-digest-log <file> (needs --deterministic)] [--d3d-recorder inline|deferred|thread (deferred needs --deterministic)]\n"
    "            [--d3d-ring <KiB> (a power of two from 64 to 16384)] [--d3d-copy prefetch|plain]\n"
    "            [--thread-layout default|m18 (PS Vita only; m18 by default) [--game-cpu 0|1 (with m18; 1 by default)]]\n"
    "            [--d3d-resident on|off (--renderer gxm or null)] [--recorder-cpu any|0-3 (PS Vita, --d3d-recorder thread)]\n"
    "            [--cpu3 auto|on|off (PS Vita, with m18; auto by default)] [--d3d-change-census <first>-<last>]\n"
    "       jsrf --check-layout\n";

// Parses the expanded arguments once, so options from a file use the same validation as explicit arguments.
// `default_catch_up` is the platform's --catch-up default (spec M16-D12), applied after the loop so that a deterministic
// run can drop it and an explicit value is checked against --deterministic.
static std::optional<Options> parse_arguments(int argc, char** argv, const std::filesystem::path& exe_dir,
                                              uint32_t default_catch_up, bool gxm_available, std::string& err) {
    Options o;
    // The first --gxm-* option named other than --gxm-identities, "" if none: they all need --renderer gxm (M17-D22).
    std::string first_gxm_option;
    // Whether --cache-opaque-scan was named, even as =off: the renderer check does not depend on the value.
    bool cache_opaque_scan_given = false;
    bool have_data = false;
    bool have_catch_up = false;
    bool have_ab_every = false;
    bool game_cpu_given = false;   // --game-cpu needs --thread-layout m18, given before or after it
    bool thread_layout_given = false;   // without it the PS Vita takes m18 (spec M18-D10)
    bool d3d_recorder_given = false;    // without it the PS Vita may take thread (spec M18-D4.5, D10)
    bool cpu3_given = false;            // without it m18 on the PS Vita takes auto (spec M18-D5, the CPU3 amendment)
    bool d3d_resident_given = false;    // without it gxm on the PS Vita takes on (spec M18-D4.11)
    // Defaults that live next to the executable.
    o.userdata = exe_dir / "userdata";
    o.log_file = exe_dir / "jsrf.log";
    o.symbols = exe_dir / "symbols";
    for (int i = 1; i < argc; ++i) {  // argv[0] is the program name
        const std::string_view a = argv[i];
        note_hybrid_only(a, o.hybrid_only_options);
        if (a == "--check-layout") {
            o.check_layout = true;
            continue;
        }
        if (a == "--hidden-window") {
            o.hidden_window = true;
            continue;
        }
        if (a == "--deterministic") {
            o.deterministic = true;
            continue;
        }
        if (a == "--unpaced") {
            o.unpaced = true;
            continue;
        }
        if (a == "--keep-every-frame") {
            o.keep_every_frame = true;
            continue;
        }
        if (a == "--replay-describe") {
            o.replay_describe = true;
            continue;
        }
        if (a == "--replay-draws") {
            // Draw counts from 1, below draw_cut_frame_number's scale of 100000 (host_native/frame_replay.h).
            const std::string value = i + 1 < argc ? argv[++i] : "";
            std::vector<uint32_t> counts;
            size_t start = 0;
            bool good = !value.empty();
            while (good) {
                const size_t comma = value.find(',', start);
                const std::string item = value.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                uint32_t count = 0;
                good = parse_bounded(item, 1, 99999, count);
                if (good) counts.push_back(count);
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            if (!good) {
                err = "--replay-draws needs draw counts from 1 to 99999, separated by commas";
                return std::nullopt;
            }
            std::sort(counts.begin(), counts.end());
            counts.erase(std::unique(counts.begin(), counts.end()), counts.end());
            o.replay_draws = counts;
            continue;
        }
        if (a == "--mute") {
            o.mute = true;
            continue;
        }
        if (a == "--run-for") {
            // Whole seconds, 1 to 86400 (a day): a test harness needs a bound, not a duration format.
            constexpr const char* kRunForError = "--run-for needs a whole number of seconds from 1 to 86400";
            if (i + 1 >= argc) {
                err = kRunForError;
                return std::nullopt;
            }
            const std::string value = argv[++i];
            char* end = nullptr;
            const long seconds = std::strtol(value.c_str(), &end, 10);
            if (value.empty() || *end != '\0' || seconds < 1 || seconds > 86400) {
                err = kRunForError;
                return std::nullopt;
            }
            o.run_for_seconds = uint32_t(seconds);
            continue;
        }
        if (a == "--probe-frames") {
            if (i + 1 >= argc || !parse_frame_list(argv[++i], o.probe_frames)) {
                err = "--probe-frames needs a comma-separated list of frame numbers";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--thread-census") {
            // Spec M18-D10: the census reads the Vita kernel's thread and CPU statistics, which no desktop gives. gxm's
            // availability is the PS Vita build's (cli.h).
            if (!gxm_available) {
                err = "--thread-census is PS Vita only";
                return std::nullopt;
            }
            if (i + 1 >= argc || !parse_measure_windows(argv[++i], o.thread_census_windows)) {
                err = "--thread-census needs comma-separated windows of frames (121-1111) or of game ticks "
                      "(t3600-4400), each first-last with first <= last (at most 64)";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--scene-windows") {
            // Spec M18-D0: the reference is the hybrid host's deterministic run, so it works everywhere, in any mode.
            if (i + 1 >= argc || !parse_measure_windows(argv[++i], o.scene_windows)) {
                err = "--scene-windows needs comma-separated windows of frames (121-1111) or of game ticks "
                      "(t3600-4400), each first-last with first <= last (at most 64)";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--rhi-census-windows") {
            if (i + 1 >= argc || !parse_frame_ranges(argv[++i], o.rhi_census_windows)) {
                err = "--rhi-census-windows needs comma-separated inclusive frame ranges from frame 1, "
                      "such as 121-1111,1171-1441 (at most 64)";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--render-stall") {
            // "1329:9000": the frame, then 1 ms to 10 minutes.
            const std::string value = i + 1 < argc ? argv[++i] : "";
            const size_t colon = value.find(':');
            RenderStall stall;
            uint32_t frame = 0;
            if (colon == std::string::npos || !parse_bounded(value.substr(0, colon), 0, 0xFFFFFFFFu, frame) ||
                !parse_bounded(value.substr(colon + 1), 1, 600000, stall.milliseconds)) {
                err = "--render-stall needs <frame>:<milliseconds>, the delay from 1 to 600000";
                return std::nullopt;
            }
            stall.frame = frame;
            o.render_stall = stall;
            continue;
        }
        if (a == "--recording-budget") {
            uint32_t budget = 0;
            if (i + 1 >= argc || !parse_bounded(argv[++i], 0, 8, budget)) {
                err = "--recording-budget needs a whole number from 0 to 8";
                return std::nullopt;
            }
            o.recording_budget = budget;
            continue;
        }
        if (a == "--recording-arena") {
            uint32_t mib = 0;
            if (i + 1 >= argc || !parse_bounded(argv[++i], 0, 64, mib)) {
                err = "--recording-arena needs a whole number of MiB from 0 to 64";
                return std::nullopt;
            }
            o.recording_arena_mib = mib;
            continue;
        }
        if (a == "--probe-dir") {
            // The folder must exist: the backend writes into it during the run, so a typo fails at startup instead.
            std::error_code ec;
            if (i + 1 >= argc || !std::filesystem::is_directory(platform::file_path(argv[i + 1]), ec)) {
                err = "--probe-dir: folder does not exist";
                return std::nullopt;
            }
            o.probe_dir = platform::file_path(argv[++i]).string();
            continue;
        }
        if (a == "--shader-identities") {
            // Like --probe-dir: the backend writes into the folder during the run, so it must exist at startup.
            std::error_code ec;
            if (i + 1 >= argc || !std::filesystem::is_directory(platform::file_path(argv[i + 1]), ec)) {
                err = "--shader-identities: folder does not exist";
                return std::nullopt;
            }
            o.shader_identity_dir = platform::file_path(argv[++i]).string();
            continue;
        }
        if (a == "--poke") {
            if (i + 1 >= argc) {
                err = "--poke needs a value";
                return std::nullopt;
            }
            const std::optional<lockstep::Poke> poke = lockstep::parse_poke(argv[++i], err);
            if (!poke) return std::nullopt;
            o.pokes.push_back(*poke);
            continue;
        }
        if (a == "--skip-draw-every") {
            if (i + 1 >= argc || !parse_bounded(argv[++i], 2, 1000, o.skip_draw_every)) {
                err = "--skip-draw-every needs a whole number from 2 to 1000";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--catch-up") {
            if (i + 1 >= argc || !parse_bounded(argv[++i], 1, 4, o.catch_up_ticks)) {
                err = "--catch-up needs a whole number from 1 to 4";
                return std::nullopt;
            }
            have_catch_up = true;
            continue;
        }
        if (a == "--tick-dump") {
            uint32_t tick = 0;
            if (i + 1 >= argc || !parse_bounded(argv[++i], 0, 0xFFFFFFFFu, tick)) {
                err = "--tick-dump needs one tick number";
                return std::nullopt;
            }
            o.tick_dump = tick;
            continue;
        }
        if (a == "--game-phase-timers") { o.game_phase_timers = true; continue; }
        if (a == "--d3d-discard") { o.d3d_discard = true; continue; }
        if (a == "--d3d-change-census") {
            std::vector<std::pair<uint64_t, uint64_t>> range;
            if (i + 1 >= argc || !parse_frame_ranges(argv[++i], range) || range.size() != 1) {
                err = "--d3d-change-census needs one inclusive frame range, such as 1171-1441";
                return std::nullopt;
            }
            o.d3d_change_census = true;
            o.d3d_change_census_first = range[0].first;
            o.d3d_change_census_last = range[0].second;
            continue;
        }
        if (a == "--d3d-recorder") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            d3d_recorder_given = true;
            if (value == "inline") {
                o.d3d_recorder = D3dRecorder::Inline;
            } else if (value == "deferred") {
                o.d3d_recorder = D3dRecorder::Deferred;
            } else if (value == "thread") {
                o.d3d_recorder = D3dRecorder::Thread;
            } else {
                err = "--d3d-recorder needs inline, deferred or thread";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--thread-layout") {
            // Spec M18-D5: places the Vita's threads by role; a desktop places none (its thread priorities are xplat's
            // four levels, and no CPU mask is set).
            if (!gxm_available) {
                err = "--thread-layout is PS Vita only";
                return std::nullopt;
            }
            const std::string value = i + 1 < argc ? argv[++i] : "";
            thread_layout_given = true;
            if (value == "default") {
                o.thread_layout = ThreadLayout::Default;
            } else if (value == "m18") {
                o.thread_layout = ThreadLayout::M18;
            } else {
                err = "--thread-layout needs default or m18";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--game-cpu") {
            // Spec M18-D5: the game thread's CPU under --thread-layout m18; the render thread takes the other of CPU0
            // and CPU1 (CPU2 holds libgxm's display queue and the timer/DPC thread).
            if (!gxm_available) {
                err = "--game-cpu is PS Vita only";
                return std::nullopt;
            }
            uint32_t cpu = 0;
            if (i + 1 >= argc || !parse_bounded(argv[++i], 0, 1, cpu)) {
                err = "--game-cpu needs 0 or 1";
                return std::nullopt;
            }
            o.game_cpu = int(cpu);
            game_cpu_given = true;
            continue;
        }
        if (a == "--draw-thread") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "off" || value == "serial" || value == "overlap") {
                o.draw_thread = value == "serial"    ? DrawThread::Serial
                              : value == "overlap"   ? DrawThread::Overlap
                                                     : DrawThread::Off;
                continue;
            }
            err = "--draw-thread needs off, serial or overlap";
            return std::nullopt;
        }
        if (a == "--overlap-page-census-frames") {
            std::vector<std::pair<uint64_t, uint64_t>> range;
            if (i + 1 >= argc || !parse_frame_ranges(argv[++i], range) || range.size() != 1) {
                err = "--overlap-page-census-frames needs one inclusive frame range, such as 1171-1441";
                return std::nullopt;
            }
            o.overlap_census_first = uint32_t(std::min<uint64_t>(range[0].first, 0xFFFFFFFFull));
            o.overlap_census_last = uint32_t(std::min<uint64_t>(range[0].second, 0xFFFFFFFFull));
            continue;
        }
        if (a == "--d3d-front") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "inline") {
                o.d3d_front = D3dFront::Inline;
            } else if (value == "deferred") {
                o.d3d_front = D3dFront::Deferred;
            } else if (value == "thread") {
                o.d3d_front = D3dFront::Thread;
            } else {
                err = "--d3d-front needs inline, deferred or thread";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--split-updates") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value != "on" && value != "off") {
                err = "--split-updates needs on or off";
                return std::nullopt;
            }
            o.split_updates = value == "on";
            continue;
        }
        if (a == "--overlap-copies") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value != "on" && value != "off") {
                err = "--overlap-copies needs on or off";
                return std::nullopt;
            }
            o.overlap_copies = value == "on";
            continue;
        }
        if (a == "--overlap-skip-draw") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value != "on" && value != "off") {
                err = "--overlap-skip-draw needs on or off";
                return std::nullopt;
            }
            o.overlap_skip_draw = value == "on";
            continue;
        }
        if (a == "--overlap-tick-budget") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            char* end = nullptr;
            const long ms = std::strtol(value.c_str(), &end, 10);
            if (value.empty() || *end != 0 || ms < 0 || ms > 1000) {
                err = "--overlap-tick-budget needs a number of milliseconds, 0 to 1000";
                return std::nullopt;
            }
            o.overlap_tick_budget_ms = int(ms);
            continue;
        }
        if (a == "--d3d-resident") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value != "on" && value != "off") {
                err = "--d3d-resident needs on or off";
                return std::nullopt;
            }
            o.d3d_resident = value == "on";
            d3d_resident_given = true;
            continue;
        }
        if (a == "--cpu3") {
            // Spec M18-D5, the CPU3 amendment: the timer/DPC thread and the recorder on CPU3 when the kernel allows
            // it; resolve_cpu3 asks the kernel before boot.
            if (!gxm_available) {
                err = "--cpu3 is PS Vita only";
                return std::nullopt;
            }
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "auto") {
                o.cpu3 = Cpu3::Auto;
            } else if (value == "on") {
                o.cpu3 = Cpu3::On;
            } else if (value == "off") {
                o.cpu3 = Cpu3::Off;
            } else {
                err = "--cpu3 needs auto, on or off";
                return std::nullopt;
            }
            cpu3_given = true;
            continue;
        }
        if (a == "--recorder-cpu") {
            // Spec M18-D5: the recorder thread on one CPU, at its own priority. CPU3 is the system's (VitaSDK
            // SCE_KERNEL_CPU_MASK_SYSTEM); set_up_measurements checks that the kernel lets the run use it.
            if (!gxm_available) {
                err = "--recorder-cpu is PS Vita only";
                return std::nullopt;
            }
            const std::string value = i + 1 < argc ? argv[++i] : "";
            uint32_t cpu = 0;
            if (value == "any") {
                o.recorder_cpu = -1;
            } else if (parse_bounded(value, 0, 3, cpu)) {
                o.recorder_cpu = int(cpu);
            } else {
                err = "--recorder-cpu needs any or a CPU from 0 to 3";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--d3d-ring") {
            uint32_t kib = 0;
            // Spec M18-D10: a power of two, so a position in the ring is a mask of the count.
            if (i + 1 >= argc || !parse_bounded(argv[++i], 64, 16384, kib) || (kib & (kib - 1)) != 0) {
                err = "--d3d-ring needs a power of two from 64 to 16384 (KiB)";
                return std::nullopt;
            }
            o.d3d_ring_kib = kib;
            continue;
        }
        if (a == "--d3d-copy") {
            // Spec M18-D4.2: the front's copy of a packet's views, prefetching or memcpy (the device's comparison).
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "prefetch") {
                o.d3d_copy = D3dCopy::Prefetch;
            } else if (value == "plain") {
                o.d3d_copy = D3dCopy::Plain;
            } else {
                err = "--d3d-copy needs prefetch or plain";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--gpu-vertices") { o.gpu_vertices = true; continue; }
        if (a == "--stock-clocks") { o.stock_clocks = true; continue; }
        if (a == "--renderer") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "sdlgpu") {
                o.renderer = Renderer::SdlGpu;
            } else if (value == "gles2") {
                o.renderer = Renderer::Gles2;
            } else if (value == "null") {
                o.renderer = Renderer::Null;
            } else if (value == "gxm" && !gxm_available) {
                // M17-D22: libgxm exists only on the PS Vita, so the choice is a bad command line elsewhere rather
                // than a renderer that fails later.
                err = "--renderer gxm is PS Vita only";
                return std::nullopt;
            } else if (value == "gxm") {
                o.renderer = Renderer::Gxm;
            } else {
                err = gxm_available ? "--renderer needs sdlgpu, gles2, null or gxm"
                                    : "--renderer needs sdlgpu, gles2 or null";
                return std::nullopt;
            }
            continue;
        }
        if (option_name(a) == "--cache-opaque-scan") {
            // Lever 5 (M17-D12): both renderers that run the opaque-alpha certificate. The renderer is checked after
            // the loop, because an option file may name it later.
            cache_opaque_scan_given = true;
            if (!parse_on_off(a, "--cache-opaque-scan", o.cache_opaque_scan)) {
                err = "--cache-opaque-scan needs =on or =off";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--gxm-headroom-bytes") {
            // M17-D3's held block: the native host's own option, so it needs no renderer.
            if (i + 1 >= argc || !parse_u64(argv[++i], o.gxm_headroom_bytes)) {
                err = "--gxm-headroom-bytes needs a whole number of bytes";
                return std::nullopt;
            }
            continue;
        }
        if (a.substr(0, 6) == "--gxm-" && a != "--gxm-identities") {
            // The renderer's own options (M17-D22). Each is checked against --renderer gxm after the loop, because
            // an option file may name them before the renderer.
            if (first_gxm_option.empty()) first_gxm_option = std::string(option_name(a));
            if (a == "--gxm-strict-bank") { o.gxm_strict_bank = true; continue; }
            if (a == "--gxm-gles2-compat") { o.gxm_gles2_compat = true; continue; }
            // The M17-D12 levers 1-4 take =on or =off, so that a later option or an option file can switch one back.
            const std::string_view name = option_name(a);
            bool* const lever = name == "--gxm-quantize-lod-bias" ? &o.gxm_quantize_lod_bias :
                                name == "--gxm-half-chains"       ? &o.gxm_half_chains :
                                name == "--gxm-drop-depth-store"  ? &o.gxm_drop_depth_store :
                                name == "--gxm-alpha-one-targets" ? &o.gxm_alpha_one_targets :
                                name == "--gxm-resident-mirror"   ? &o.gxm_resident_mirror :
                                name == "--gxm-validate"          ? &o.gxm_validate :
                                name == "--gxm-native-vertex-math" ? &o.gxm_native_vertex_math : nullptr;
            if (lever) {
                if (!parse_on_off(a, name, *lever)) {
                    err = std::string(name) + " needs =on or =off";
                    return std::nullopt;
                }
                continue;
            }
            if (a == "--gxm-scope-windows") {
                if (i + 1 >= argc || !parse_frame_ranges(argv[++i], o.gxm_scope_windows)) {
                    err = "--gxm-scope-windows needs comma-separated inclusive frame ranges from frame 1, "
                          "such as 121-1111,1171-1441 (at most 64)";
                    return std::nullopt;
                }
                continue;
            }
            if (a == "--gxm-gpu-live") {
                // Razor GPU live metrics (gxm/m17/gpu_live.h): SceRazorGpuLiveMetricsGroup 0-3.
                uint32_t group = 0;
                if (i + 1 >= argc || !parse_bounded(argv[++i], 0, 3, group)) {
                    err = "--gxm-gpu-live needs a Razor metrics group from 0 to 3";
                    return std::nullopt;
                }
                o.gxm_gpu_live = int(group);
                continue;
            }
            if (a == "--gxm-display-queue") {
                // M17-D13's trial: three or four display images queued ahead.
                if (i + 1 >= argc || !parse_bounded(argv[++i], 3, 4, o.gxm_display_queue)) {
                    err = "--gxm-display-queue needs 3 or 4";
                    return std::nullopt;
                }
                continue;
            }
            if (a == "--gxm-bank" || a == "--gxm-miss-file") {
                // Device paths such as ux0:data/jsrf/gxm-bank.bin: kept as given, not resolved on the host.
                if (i + 1 >= argc || std::string_view(argv[i + 1]).empty()) {
                    err = std::string(a) + " needs a path";
                    return std::nullopt;
                }
                (a == "--gxm-bank" ? o.gxm_bank_path : o.gxm_miss_path) = argv[++i];
                continue;
            }
            err = "unknown option: " + std::string(a);
            return std::nullopt;
        }
        if (a == "--gxm-identities") {
            // Like --shader-identities: the collector writes into the folder during the run, so it must exist.
            std::error_code ec;
            if (i + 1 >= argc || !std::filesystem::is_directory(platform::file_path(argv[i + 1]), ec)) {
                err = "--gxm-identities: folder does not exist";
                return std::nullopt;
            }
            // The identity files hold programs derived from the game (AGENTS rule 3, M17-D10).
            if (path_is_inside_repository(platform::file_path(argv[i + 1]))) {
                err = "--gxm-identities: the folder is inside the repository (it holds data derived from the game)";
                return std::nullopt;
            }
            o.gxm_identity_dir = platform::file_path(argv[++i]);
            continue;
        }
        if (a == "--record-frames") {
            // One inclusive range of executed frames, from frame 1, of at most kMaxRecordedFrames (M17-D18).
            std::vector<std::pair<uint64_t, uint64_t>> ranges;
            if (i + 1 >= argc || !parse_frame_ranges(argv[++i], ranges) || ranges.size() != 1) {
                err = "--record-frames needs one range <first>-<last> of frames from 1";
                return std::nullopt;
            }
            const std::string why = check_record_range(RecordRange{ranges[0].first, ranges[0].second});
            if (!why.empty()) {
                err = "--record-frames: " + why;
                return std::nullopt;
            }
            o.record_frames = ranges[0];
            continue;
        }
        if (a == "--record-dir" || a == "--replay-dir") {
            // Like --probe-dir: the folder is written (or read) during the run, so it must exist at startup. The files
            // hold the game's textures, vertices and colour, so a folder inside the repository is refused (rule 3).
            std::error_code ec;
            if (i + 1 >= argc || !std::filesystem::is_directory(platform::file_path(argv[i + 1]), ec)) {
                err = std::string(a) + ": folder does not exist";
                return std::nullopt;
            }
            if (path_is_inside_repository(platform::file_path(argv[i + 1]))) {
                err = std::string(a) + ": the folder is inside the repository (frame recordings hold data from the game)";
                return std::nullopt;
            }
            (a == "--record-dir" ? o.record_dir : o.replay_dir) = platform::file_path(argv[++i]);
            continue;
        }
        if (a == "--stack-scrub") {
            o.stack_scrub = true;
            continue;
        }
        if (a == "--ab") {
            if (i + 1 >= argc || !parse_name_list(argv[++i], o.ab)) {
                err = "--ab needs a comma-separated list of replacement names";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--ab-every") {
            constexpr const char* kAbEveryError = "--ab-every needs a whole number from 1 to 4294967295";
            if (i + 1 >= argc) {
                err = kAbEveryError;
                return std::nullopt;
            }
            const std::string value = argv[++i];
            char* end = nullptr;
            const unsigned long long every = std::strtoull(value.c_str(), &end, 10);
            if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos || *end != '\0' ||
                every < 1 || every > 0xFFFFFFFFull) {
                err = kAbEveryError;
                return std::nullopt;
            }
            o.ab_every = uint32_t(every);
            have_ab_every = true;
            continue;
        }
        if (a == "--dump-frame") {
            std::vector<uint64_t> one;
            if (i + 1 >= argc || !parse_frame_list(argv[++i], one) || one.size() != 1 || one[0] == 0) {
                err = "--dump-frame needs one frame number from 1";
                return std::nullopt;
            }
            o.dump_frame = one[0];
            continue;
        }
        // Every remaining flag takes one value; pick which field that value goes into.
        std::filesystem::path* target = nullptr;
        if (a == "--xbe") target = &o.xbe;
        else if (a == "--data") target = &o.data, have_data = true;
        else if (a == "--userdata") target = &o.userdata;
        else if (a == "--log") target = &o.log_file;
        else if (a == "--symbols") target = &o.symbols;
        else if (a == "--input-script") target = &o.input_script;
        else if (a == "--record") target = &o.record;
        else if (a == "--hash-log") target = &o.hash_log;
        else if (a == "--hash-compare") target = &o.hash_compare;
        else if (a == "--frame-digest-log") target = &o.frame_digest_log;
        else if (a == "--tick-hash-log") target = &o.tick_hash_log;
        else if (a == "--dump-dir") target = &o.dump_dir;
        else if (a == "--audio-dump") target = &o.audio_dump;
        else if (a == "--rhi-census") target = &o.rhi_census;
        else if (a == "--overlap-page-census") target = &o.overlap_page_census;
        else if (a == "--replacements") {
            if (i + 1 >= argc) {
                err = "--replacements needs a value";
                return std::nullopt;
            }
            const std::string value = argv[++i];
            o.replacements = value == "none" ? value : platform::file_path(value).string();
            continue;
        }
        else if (a == "--recompiled") {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).empty()) {
                err = "--recompiled needs a value";
                return std::nullopt;
            }
            o.recompiled = argv[++i];
            continue;
        }
        if (!target) {
            err = "unknown argument " + std::string(a);
            return std::nullopt;
        }
        if (i + 1 >= argc || (a == "--rhi-census" && std::string_view(argv[i + 1]).empty())) {
            err = std::string(a) + " needs a value";
            return std::nullopt;
        }
        *target = platform::file_path(argv[++i]);
    }
    if (o.unpaced && !o.deterministic) {
        err = "--unpaced needs --deterministic";
        return std::nullopt;
    }
    // Spec M17-D16: the game thread then waits for the render thread whenever every recording is in use. Only the run
    // token and the virtual clock keep that wait out of what the game sees, as for --record-frames.
    if (o.keep_every_frame && !o.deterministic) {
        err = "--keep-every-frame needs --deterministic";
        return std::nullopt;
    }
    // A replay runs recorded frames and loads no game, so it is the one run that needs no XBE.
    if (!o.check_layout && o.replay_dir.empty() && o.xbe.empty()) {
        err = "--xbe is required";
        return std::nullopt;
    }
    // Input files (spec M4a §4.2) are checked here so a typo fails before the window and the GPU device exist. The
    // script's contents are parsed by boot(), which logs a bad line with its number.
    std::error_code ec;
    if (!o.input_script.empty() && !std::filesystem::is_regular_file(o.input_script, ec)) {
        err = "--input-script: file does not exist";
        return std::nullopt;
    }
    if (!o.record.empty()) {
        const std::filesystem::path folder = o.record.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--record: folder does not exist";
            return std::nullopt;
        }
        // Recording into the script being played would empty it before it is read.
        if (!o.input_script.empty() &&
            platform::comparison_path(o.record) == platform::comparison_path(o.input_script)) {
            err = "--record must name a different file than --input-script";
            return std::nullopt;
        }
    }
    if (o.record_frames.has_value() != !o.record_dir.empty()) {
        err = "--record-frames and --record-dir go together";
        return std::nullopt;
    }
    // The recorded frame numbers name the same frames only in a deterministic run (M17-D18), as with the hash log.
    if (o.record_frames && !o.deterministic) {
        err = "--record-frames needs --deterministic";
        return std::nullopt;
    }
    if (!o.replay_dir.empty() && o.record_frames) {
        err = "--replay-dir cannot be combined with --record-frames";
        return std::nullopt;
    }
    if (!o.replay_draws.empty() && o.replay_dir.empty()) {
        err = "--replay-draws needs --replay-dir";
        return std::nullopt;
    }
    if (o.replay_describe && o.replay_dir.empty()) {
        err = "--replay-describe needs --replay-dir";
        return std::nullopt;
    }
    // Amendment A8 (as ruled in Task 7 fix round 1): every lockstep option needs --deterministic. In normal mode the
    // per-frame hash would read heap pages after the arena's lock is released, while other guest threads may free or
    // decommit them; under the run token the walk is race-free.
    if (!o.hash_log.empty() && !o.deterministic) {
        err = "--hash-log needs --deterministic";
        return std::nullopt;
    }
    if (!o.hash_compare.empty() && !o.deterministic) {
        err = "--hash-compare needs --deterministic";
        return std::nullopt;
    }
    // Spec M18-D10: the digests name the same frames only in a deterministic run, as the hash log's lines do.
    if (!o.frame_digest_log.empty() && !o.deterministic) {
        err = "--frame-digest-log needs --deterministic";
        return std::nullopt;
    }
    // Spec M18-D10: the PS Vita's layout defaults, which plan Task T3.8's device session kept: the m18 layout passed
    // pass rules 2 and 5 against the old one, and the game thread on CPU1 had the better free-roam median of the two
    // CPUs (docs/superpowers/notes/2026-10-19-m18-t3-device.md). A desktop places no thread, so its layout stays.
    if (gxm_available && !thread_layout_given) o.thread_layout = ThreadLayout::M18;
    if (gxm_available && !game_cpu_given) o.game_cpu = kVitaGameCpu;
    if (game_cpu_given && o.thread_layout != ThreadLayout::M18) {
        err = "--game-cpu needs --thread-layout m18";
        return std::nullopt;
    }
    // Spec M18-D5, the CPU3 amendment (the user, 2026-10-27: "We have 4 cores we can use. We have capunlocker."): under
    // m18 the PS Vita uses CPU3 whenever the kernel allows it.
    if (gxm_available && !cpu3_given && o.thread_layout == ThreadLayout::M18) o.cpu3 = Cpu3::Auto;
    if (cpu3_given && o.cpu3 != Cpu3::Off && o.thread_layout != ThreadLayout::M18) {
        err = "--cpu3 needs --thread-layout m18";
        return std::nullopt;
    }
    // Spec M18-D4.5: the Vita does not time-slice equal priorities, and at the default layout CRI's ADX server runs at
    // 191, the recorder's own priority; under m18 the ADX server's LOW is 180.
    if (o.d3d_recorder == D3dRecorder::Thread && gxm_available && o.thread_layout != ThreadLayout::M18) {
        err = "--d3d-recorder thread needs --thread-layout m18 on the PS Vita";
        return std::nullopt;
    }
    // Spec M18-D4.5: deferred mode runs the back a frame late on the game's thread, an identity check only.
    if (o.d3d_recorder == D3dRecorder::Deferred && !o.deterministic) {
        err = "--d3d-recorder deferred needs --deterministic";
        return std::nullopt;
    }
    if (!o.pokes.empty() && !o.deterministic) {
        err = "--poke needs --deterministic";
        return std::nullopt;
    }
    if ((o.dump_frame.has_value() || o.tick_dump.has_value()) != !o.dump_dir.empty()) {
        err = "--dump-frame or --tick-dump and --dump-dir go together";
        return std::nullopt;
    }
    if (o.dump_frame && o.tick_dump) {
        err = "--tick-dump and --dump-frame write to the same folder; give one";
        return std::nullopt;
    }
    // Spec M16-D12: the draw-tick developer options compare ticks, which only deterministic runs make comparable.
    if (o.skip_draw_every != 0 && !o.deterministic) {
        err = "--skip-draw-every needs --deterministic";
        return std::nullopt;
    }
    if (!o.tick_hash_log.empty() && !o.deterministic) {
        err = "--tick-hash-log needs --deterministic";
        return std::nullopt;
    }
    if (o.tick_dump && !o.deterministic) {
        err = "--tick-dump needs --deterministic";
        return std::nullopt;
    }
    // Spec M16-D12: catch-up changes what the game does per shown frame, and a deterministic run must stay a function of
    // the input (AGENTS lockstep rules). Only an explicit value conflicts; the platform default yields to the mode.
    if (have_catch_up && o.catch_up_ticks > 1 && o.deterministic) {
        err = "--catch-up above 1 needs normal mode (it cannot be combined with --deterministic)";
        return std::nullopt;
    }
    if (!have_catch_up) o.catch_up_ticks = o.deterministic ? 1 : default_catch_up;
    // Spec M18-D9: the timers install the draw-tick hook, and only runs without it stay byte-identical (draw_tick.h).
    if (o.game_phase_timers && o.deterministic) {
        err = "--game-phase-timers needs normal mode (it installs the draw-tick hook; it cannot be combined with "
              "--deterministic)";
        return std::nullopt;
    }
    // Spec M18-D10: a measurement mode whose frames hold no draw, so nothing may compare them or their images.
    if (o.d3d_discard && (o.deterministic || !o.probe_frames.empty() || o.record_frames)) {
        err = "--d3d-discard is for timing runs only; it cannot be combined with --deterministic, --probe-frames or "
              "--record-frames";
        return std::nullopt;
    }
    // Spec M19-D1: the overlapped draw reads state the next update is writing, so its output is no function of the
    // input. --ab and --record-frames need --deterministic, so this refuses them too.
    if (o.draw_thread == DrawThread::Overlap && o.deterministic) {
        err = "--draw-thread overlap needs normal mode (it cannot be combined with --deterministic)";
        return std::nullopt;
    }
    // Spec M25-D3: the split worker's matrix stack and the overlap's copy both take the matrix library's per-thread
    // redirect, which serves one of them at a time.
    // Spec M26-D1: deferred runs the log on the game thread at fixed points, the identity test. Thread may run with
    // --deterministic too: the front thread is a host thread that moves no virtual time, so its frames must still be
    // inline's (the race test, M26-D7).
    if (o.d3d_front == D3dFront::Deferred && !o.deterministic) {
        err = "--d3d-front deferred needs --deterministic";
        return std::nullopt;
    }
    // Spec M26 with M19: the front thread beside the overlapped draw thread, which produces the log while a job runs (the
    // front owner moves at each post and join). Serial gains nothing (the game thread waits for the draw), and deferred
    // needs --deterministic, which the draw thread refuses.
    if (o.d3d_front != D3dFront::Inline && o.draw_thread != DrawThread::Off &&
        !(o.d3d_front == D3dFront::Thread && o.draw_thread == DrawThread::Overlap)) {
        err = "--d3d-front thread combines with --draw-thread overlap only (serial: the game thread waits for the draw "
              "anyway)";
        return std::nullopt;
    }
    if (o.split_updates && o.draw_thread == DrawThread::Overlap) {
        err = "--split-updates on cannot be combined with --draw-thread overlap";
        return std::nullopt;
    }
    // Spec M25 ruling R10: the split class's tasks all write and read back two fields of one shared object, so two halves
    // running at once race on it (the title's buses flickered, s93); deterministic mode runs the halves in order.
    if (o.split_updates && !o.deterministic) {
        err = "--split-updates on needs --deterministic: in normal mode the split class's tasks race on a shared "
              "object (spec M25 R10)";
        return std::nullopt;
    }
    if (!o.overlap_page_census.empty() && o.draw_thread == DrawThread::Off) {
        err = "--overlap-page-census needs --draw-thread serial or overlap";
        return std::nullopt;
    }
    if (o.overlap_skip_draw && o.draw_thread != DrawThread::Overlap) {
        err = "--overlap-skip-draw on needs --draw-thread overlap";
        return std::nullopt;
    }
    if (o.overlap_tick_budget_ms >= 0 && !o.overlap_skip_draw) {
        err = "--overlap-tick-budget needs --overlap-skip-draw on";
        return std::nullopt;
    }
    if (o.dump_frame && !o.deterministic) {
        err = "--dump-frame needs --deterministic";
        return std::nullopt;
    }
    // Spec M7-D4: the original runs with its bytes put back, which is safe only under the run token.
    if (!o.ab.empty() && !o.deterministic) {
        err = "--ab needs --deterministic";
        return std::nullopt;
    }
    if (have_ab_every && o.ab.empty()) {
        err = "--ab-every needs --ab";
        return std::nullopt;
    }
    // Spec M11-D8: rows that are not replaced run their original with its bytes put back, as A/B does.
    if (o.stack_scrub && !o.deterministic) {
        err = "--stack-scrub needs --deterministic";
        return std::nullopt;
    }
    // Spec M13-D11: the recompiled rows share one CPU context and switch stacks themselves, both of which need one guest
    // thread at a time on its stack block.
    if (!o.recompiled.empty() && !o.deterministic) {
        err = "--recompiled needs --deterministic";
        return std::nullopt;
    }
    if (!o.replacements.empty() && o.replacements != "none" &&
        !std::filesystem::is_regular_file(std::filesystem::path(o.replacements), ec)) {
        err = "--replacements: file does not exist";
        return std::nullopt;
    }
    if (!o.audio_dump.empty()) {
        const std::filesystem::path folder = o.audio_dump.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--audio-dump: folder does not exist";
            return std::nullopt;
        }
    }
    if (!o.tick_hash_log.empty()) {
        const std::filesystem::path folder = o.tick_hash_log.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--tick-hash-log: folder does not exist";
            return std::nullopt;
        }
        if (!o.hash_log.empty() &&
            platform::comparison_path(o.hash_log) == platform::comparison_path(o.tick_hash_log)) {
            err = "--tick-hash-log must name a different file than --hash-log";
            return std::nullopt;
        }
    }
    if (!o.frame_digest_log.empty()) {
        const std::filesystem::path folder = o.frame_digest_log.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--frame-digest-log: folder does not exist";
            return std::nullopt;
        }
    }
    if (!o.dump_dir.empty() && !std::filesystem::is_directory(o.dump_dir, ec)) {
        err = "--dump-dir: folder does not exist";
        return std::nullopt;
    }
    if (!o.hash_compare.empty() && !std::filesystem::is_regular_file(o.hash_compare, ec)) {
        err = "--hash-compare: file does not exist";
        return std::nullopt;
    }
    if (!o.hash_log.empty()) {
        const std::filesystem::path folder = o.hash_log.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--hash-log: folder does not exist";
            return std::nullopt;
        }
        if (!o.hash_compare.empty() &&
            platform::comparison_path(o.hash_log) == platform::comparison_path(o.hash_compare)) {
            err = "--hash-log must name a different file than --hash-compare";
            return std::nullopt;
        }
    }
    // The game media normally sits beside default.xbe, so --data defaults to the XBE folder. A bare filename has an
    // empty parent_path(), which would name no folder at all (boot() refuses a --data folder that does not exist), so
    // that case means the current folder.
    if (!have_data) {
        o.data = o.xbe.parent_path();
        if (o.data.empty()) o.data = ".";
    }
    if (!first_gxm_option.empty() && o.renderer != Renderer::Gxm) {
        err = first_gxm_option + " requires --renderer gxm";
        return std::nullopt;
    }
    if (o.gxm_gpu_live >= 0 && o.gxm_scope_windows.empty()) {
        // The metrics are reported only over the scope windows: without one Razor would collect them for nothing.
        err = "--gxm-gpu-live needs --gxm-scope-windows";
        return std::nullopt;
    }
    if (cache_opaque_scan_given && o.renderer != Renderer::Gles2 && o.renderer != Renderer::Gxm) {
        err = "--cache-opaque-scan requires --renderer gles2 or gxm";
        return std::nullopt;
    }
    if (!o.gxm_identity_dir.empty() && o.renderer != Renderer::Null) {
        err = "--gxm-identities requires --renderer null";
        return std::nullopt;
    }
    if (!o.gxm_identity_dir.empty() && !o.rhi_census.empty()) {
        err = "--gxm-identities cannot be combined with --rhi-census (each is its own observer run)";
        return std::nullopt;
    }
    if (o.gpu_vertices && o.renderer == Renderer::Gxm) {
        err = "--gpu-vertices requires --renderer gles2 (gxm always runs NV2A vertices on the GPU)";
        return std::nullopt;
    }
    if (o.gpu_vertices && o.renderer != Renderer::Gles2) {
        err = "--gpu-vertices currently requires --renderer gles2";
        return std::nullopt;
    }
    // Spec M18-D4.5, D10: the PS Vita runs the recorder thread when the mode is not named, under the m18 layout and with
    // a renderer that runs NV2A vertex programs on the GPU (gxm, or gles2 with --gpu-vertices); plan Task T4.6's
    // device A-B kept it in garage free roam (docs/superpowers/notes/2026-10-19-m18-t4-device.md). With CPU vertex
    // programs VertexWorkers would compete for the game thread's core, so inline stays, as it does on a desktop.
    if (gxm_available && !d3d_recorder_given && o.thread_layout == ThreadLayout::M18 &&
        (o.renderer == Renderer::Gxm || (o.renderer == Renderer::Gles2 && o.gpu_vertices)))
        o.d3d_recorder = D3dRecorder::Thread;
    // Spec M18-D4.11: the gxm renderer reads resident runs where they lie, and the null renderer reads them through
    // FrameList::bytes; the GLES2 and SDL GPU backends bind offsets into one uploaded arena.
    if (gxm_available && !d3d_resident_given && o.renderer == Renderer::Gxm) o.d3d_resident = true;
    if (o.d3d_resident && o.renderer != Renderer::Gxm && o.renderer != Renderer::Null) {
        err = "--d3d-resident on needs --renderer gxm or null";
        return std::nullopt;
    }
    // Spec M18-D5: only the recorder thread can be pinned (inline and deferred run the back on the game thread).
    if (o.recorder_cpu >= 0 && o.d3d_recorder != D3dRecorder::Thread) {
        err = "--recorder-cpu needs --d3d-recorder thread";
        return std::nullopt;
    }
    if (!o.shader_identity_dir.empty() && o.renderer != Renderer::Gles2) {
        err = "--shader-identities requires --renderer gles2";
        return std::nullopt;
    }
    if (!o.rhi_census_windows.empty() && o.rhi_census.empty()) {
        err = "--rhi-census-windows requires --rhi-census";
        return std::nullopt;
    }
    if (!o.rhi_census.empty()) {
        if (o.renderer != Renderer::Null) {
            err = "--rhi-census requires --renderer null";
            return std::nullopt;
        }
        const auto folder = o.rhi_census.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--rhi-census: folder does not exist";
            return std::nullopt;
        }
        // The report opens before the guest starts. Never truncate a known
        // input or another output merely because their options share a path.
        const auto report = platform::comparison_path(o.rhi_census);
        const std::filesystem::path others[] = {o.xbe, o.input_script, o.record, o.hash_log, o.hash_compare,
                                               o.log_file, o.audio_dump,
                                               o.replacements == "none" ? "" : o.replacements};
        for (const auto& other : others) if (!other.empty() && report == platform::comparison_path(other)) {
            err = "--rhi-census must name a different file than all inputs and other outputs";
            return std::nullopt;
        }
    }
    return o;
}

bool read_option_file(const std::filesystem::path& path, std::vector<std::string>& args, std::string& err) {
    const std::filesystem::path io_path = platform::file_path(path);
    std::error_code ec;
    const bool exists = std::filesystem::exists(io_path, ec);
    if (!ec && !exists) return true;
    if (ec || !std::filesystem::is_regular_file(io_path, ec)) {
        err = "options: cannot read " + path.string();
        return false;
    }
    std::ifstream file(io_path, std::ios::binary);
    if (!file) {
        err = "options: cannot open " + path.string();
        return false;
    }

    std::vector<std::string> parsed;
    size_t line_number = 0;
    for (std::string line; std::getline(file, line);) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        // Windows editors may write a UTF-8 BOM even for this plain-text device configuration.
        if (line_number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') continue;
        const size_t split = line.find_first_of(" \t", start);
        const std::string option = line.substr(start, split == std::string::npos ? std::string::npos : split - start);
        if (option.size() < 3 || option.compare(0, 2, "--") != 0 || option == "--options" ||
            line.find('\0') != std::string::npos) {
            err = "options " + path.string() + ":" + std::to_string(line_number) +
                  ": expected one option; nested --options is not allowed";
            return false;
        }
        const size_t value = split == std::string::npos ? std::string::npos : line.find_first_not_of(" \t", split);
        const bool flag = flag_option(option);
        if ((flag && value != std::string::npos) || (!flag && value == std::string::npos)) {
            err = "options " + path.string() + ":" + std::to_string(line_number) + ": " + option +
                  (flag ? " takes no value" : " needs a value");
            return false;
        }
        parsed.push_back(option);
        if (value != std::string::npos) parsed.push_back(line.substr(value));
    }
    if (file.bad()) {
        err = "options: read error on " + path.string();
        return false;
    }
    args.insert(args.end(), parsed.begin(), parsed.end());
    return true;
}

static std::optional<Options> parse_options(int argc, char** argv, const std::filesystem::path& exe_dir,
                                            std::vector<std::string> files, uint32_t default_catch_up,
                                            bool gxm_available, std::string& err) {
    std::vector<std::string> explicit_args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--options") {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).empty()) {
                err = "--options needs a file";
                return std::nullopt;
            }
            if (!read_option_file(argv[++i], files, err)) return std::nullopt;
            continue;
        }
        explicit_args.emplace_back(option);
        // M15-D2: file arguments precede argv even when --options is last. Keep each option's value paired with
        // it during that split: a filename literally named --options must never be treated as an include.
        if (!flag_option(option) && i + 1 < argc) explicit_args.emplace_back(argv[++i]);
    }
    std::vector<std::string> arguments{argc > 0 ? argv[0] : "jsrf"};
    arguments.insert(arguments.end(), files.begin(), files.end());
    arguments.insert(arguments.end(), explicit_args.begin(), explicit_args.end());
    std::vector<char*> pointers;
    for (std::string& argument : arguments) pointers.push_back(argument.data());
    return parse_arguments(int(pointers.size()), pointers.data(), exe_dir, default_catch_up, gxm_available, err);
}

std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err) {
    return parse_options(argc, argv, exe_dir, {}, 1, JSRF_CLI_GXM_AVAILABLE, err);
}

std::optional<Options> parse_cli_with_gxm(int argc, char** argv, const std::filesystem::path& exe_dir,
                                          bool gxm_available, std::string& err) {
    return parse_options(argc, argv, exe_dir, {}, 1, gxm_available, err);
}

std::optional<Options> parse_vita_cli(int argc, char** argv, const std::filesystem::path& config, std::string& err) {
    std::vector<std::string> defaults{
        "--xbe", "ux0:data/jsrf/game/default.xbe", "--userdata", "ux0:data/jsrf/userdata",
        "--log", "ux0:data/jsrf/jsrf.log", "--renderer", "gles2"};
    if (!read_option_file(config, defaults, err)) return std::nullopt;
    // Installed newlib _start prepends a synthetic argv[0]; TMServer supplies
    // the host SELF path as its first load argument (device validation note).
    // Recognize only that leading launch path, keeping all other args strict.
    if (argc > 1) {
        const std::string_view first = argv[1];
        const size_t slash = first.find_last_of("/\\");
        if (first.substr(0, 6) == "host0:" && slash != std::string_view::npos &&
            first.substr(slash + 1) == "eboot.bin") {
            --argc;
            ++argv;
        }
    }
    // Spec M16-D12: 3 game ticks per shown frame on the Vita. Not a "--catch-up 3" among the defaults: that would
    // conflict with --deterministic, so parse_arguments resolves it once the whole command line is known.
    constexpr uint32_t kVitaCatchUp = 3;
    return parse_options(argc, argv, "app0:", std::move(defaults), kVitaCatchUp, JSRF_CLI_GXM_AVAILABLE, err);
}

std::filesystem::path exe_dir() {
    return platform::executable_path().parent_path();
}

}  // namespace host
