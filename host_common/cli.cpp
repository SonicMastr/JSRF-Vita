#include "cli.h"

#include <cstdlib>
#include <string_view>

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

// The options only the hybrid host has: they patch or run the original x86 code (spec M14-D9, Options).
constexpr std::string_view kHybridOnlyOptions[] = {"--check-layout", "--replacements", "--ab", "--ab-every",
                                                   "--stack-scrub", "--recompiled"};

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

const char* const kUsage =
    "usage: jsrf --xbe <default.xbe> [--data <dir>] [--userdata <dir>] [--log <file>] [--symbols <dir>] [--hidden-window] [--run-for <seconds>]\n"
    "            [--probe-frames <n>[,<n>...]] [--probe-dir <folder>] [--input-script <file>] [--record <file>]\n"
    "            [--deterministic [--unpaced]] [--hash-log <file>] [--hash-compare <file>]\n"
    "            [--poke <addr>=<dword>@<frame> | *<pointer>+<offset>=<dword>@<frame>] [--dump-frame <n> --dump-dir <folder>]\n"
    "            [--mute] [--audio-dump <file>] [--replacements <file>|none] [--ab <name>[,<name>...] [--ab-every <n>]]\n"
    "            [--stack-scrub] [--recompiled all|<name>[,<name>...]] [--renderer sdlgpu|gles2|null]\n"
    "       jsrf --check-layout\n";

std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err) {
    Options o;
    bool have_data = false;
    bool have_ab_every = false;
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
        if (a == "--probe-dir") {
            // The folder must exist: the backend writes into it during the run, so a typo fails at startup instead.
            std::error_code ec;
            if (i + 1 >= argc || !std::filesystem::is_directory(argv[i + 1], ec)) {
                err = "--probe-dir: folder does not exist";
                return std::nullopt;
            }
            o.probe_dir = argv[++i];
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
        if (a == "--renderer") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "sdlgpu") {
                o.renderer = Renderer::SdlGpu;
            } else if (value == "gles2") {
                o.renderer = Renderer::Gles2;
            } else if (value == "null") {
                o.renderer = Renderer::Null;
            } else {
                err = "--renderer needs sdlgpu, gles2 or null";
                return std::nullopt;
            }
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
        else if (a == "--dump-dir") target = &o.dump_dir;
        else if (a == "--audio-dump") target = &o.audio_dump;
        else if (a == "--replacements") {
            if (i + 1 >= argc) {
                err = "--replacements needs a value";
                return std::nullopt;
            }
            o.replacements = argv[++i];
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
        if (i + 1 >= argc) {
            err = std::string(a) + " needs a value";
            return std::nullopt;
        }
        *target = argv[++i];
    }
    if (o.unpaced && !o.deterministic) {
        err = "--unpaced needs --deterministic";
        return std::nullopt;
    }
    if (!o.check_layout && o.xbe.empty()) {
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
            std::filesystem::weakly_canonical(o.record, ec) == std::filesystem::weakly_canonical(o.input_script, ec)) {
            err = "--record must name a different file than --input-script";
            return std::nullopt;
        }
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
    if (!o.pokes.empty() && !o.deterministic) {
        err = "--poke needs --deterministic";
        return std::nullopt;
    }
    if (o.dump_frame.has_value() != !o.dump_dir.empty()) {
        err = "--dump-frame and --dump-dir go together";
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
            std::filesystem::weakly_canonical(o.hash_log, ec) == std::filesystem::weakly_canonical(o.hash_compare, ec)) {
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
    return o;
}

std::filesystem::path exe_dir() {
    return platform::executable_path().parent_path();
}

}  // namespace host
