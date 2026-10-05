// Spec M4a §1 criteria 1 and 2 (§5, integration): the New Game script takes the game from the title through New Game
// into the GG's Garage on five runs with a fresh --userdata each, and a recording made while the script plays holds
// exactly the script's changes and replays to the same stage. Needs JSRF_XBE. ctest runs these cases ("input: ...")
// as their own test, integration_input (tests/CMakeLists.txt, plan ruling R11): seven boots of 75 s take about 9 min.
#include <doctest/doctest.h>
#include <windows.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "input/script.h"
#include "integration_helpers.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

// Spec M4a §5: --run-for 75. The script's START presses reach New Game by poll 2700 and its last A press is released
// at poll 3390. One poll is one game tick (survey §1.3), ticks run 140-260 ahead of the presented frames from the
// title load on, and frame n comes about 1 + n / 59.94 s into the run (M3a trap-loop note §3), so poll 2700 is about
// 42-44 s in and poll 3390 about 53-55 s; the census had the stage files read from the cache within 1.2 s of New Game
// (survey §2, corrected). 75 s leaves about 20 s after the last press. tests/CMakeLists.txt derives integration_input's
// TIMEOUT from this number.
constexpr unsigned kRunForSeconds = 75;

fs::path new_game_script() {
    return fs::path(JSRF_SOURCE_DIR) / "tests" / "integration" / "inputs" / "new_game.txt";
}

// new_game.txt plus a second controller that is connected from the start and unplugged at poll 2000 (plan ruling R3: a
// port a script names is connected from the start, neutral until its first line; `disconnect` unplugs it). The
// game's hot-plug path (XGetDeviceChanges reports the removal, EnumDevices returns E_FAIL and the game re-creates its
// input layer, survey §1.2) then runs in the middle of the New Game script, which must still reach the stage. Written to the
// temp folder at test time so the 44 lines of new_game.txt are not duplicated in the repository.
fs::path write_hotplug_script() {
    const fs::path path = unique_temp_path("jsrf_input_hotplug").replace_extension(".txt");
    std::ofstream out(path, std::ios::binary);
    out << read_all(new_game_script()) << "\n# port 1: connected from the start, unplugged mid-run (plan ruling R3)\n"
        << "0 1 -\n"
        << "2000 1 disconnect\n";
    return path;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Spec M4a §1 criterion 1's marker (survey §2 and its 2026-10-04 correction). The plain opens of Stg00_* and
// mssn0101.* happen at about 4-5 s of every boot (the D: to Z: cache copy), so they prove nothing. A real New Game load
// opens the g_park BGM and then reads the two files back from the cache partition. Compared in lower case: the log keeps
// the case the game used, which the check does not depend on.
constexpr const char* kStageBgmOpen = "\\media\\z_adx\\bgm\\g_park.adx";
constexpr const char* kStageReads[] = {"\\partition5\\media\\mission\\mssn0101.bin",
                                       "\\partition5\\media\\stage\\stg00_.bin"};   // in this order

// A successful open (an NtCreateFile or NtOpenFile line ending in status 0) of a path containing `marker`.
bool opened(const std::string& text, const char* marker) {
    if (text.rfind("NtCreateFile \"", 0) != 0 && text.rfind("NtOpenFile \"", 0) != 0) return false;
    if (text.size() < 10 || text.compare(text.size() - 10, 10, "0x00000000") != 0) return false;
    return lower(text).find(marker) != std::string::npos;
}

// The kernel's `NtReadFile "<path>": first read of ...` line for a path containing `marker`.
bool read_of(const std::string& text, const char* marker) {
    return text.rfind("NtReadFile \"", 0) == 0 && lower(text).find(marker) != std::string::npos;
}

struct Boot {
    DWORD code = 0;
    fs::path log;
    std::string log_text;
    std::vector<LogLine> lines;
};

// One boot of jsrf.exe with a fresh, empty --userdata (the guest keeps its cache-partition table there, so a reused
// folder would make later runs differ from the first; M3b test), --hidden-window, --run-for 75 and `options`.
Boot boot(const std::string& xbe, const std::string& name, const std::wstring& options) {
    Boot b;
    b.log = unique_temp_path(name).replace_extension(".log");
    const fs::path userdata = unique_temp_path(name + "_ud");
    std::error_code ec;
    fs::remove_all(userdata, ec);
    fs::remove(b.log, ec);
    const std::wstring cmd = L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                             L"\" --userdata \"" + userdata.wstring() + L"\" --hidden-window --run-for " +
                             std::to_wstring(kRunForSeconds) + L" " + options + L" --log \"" + b.log.wstring() + L"\"";
    b.code = run(cmd, (kRunForSeconds + 60) * 1000);
    b.log_text = read_all(b.log);
    b.lines = parse_log(b.log_text);
    fs::remove_all(userdata, ec);
    return b;
}

// Spec M4a §1 criterion 1 for one boot: the input lines name the source, the stage marker is in the log, nothing traps or
// crashes, --run-for ends the run, and the M3a/M3b pacing checks hold (plan ruling R12: 59.94 fps +/- 5% and the
// game's QPC drift within 1% on every pacing line after the first Title*.dat open). Returns whether all held.
bool check_stage_boot(const Boot& b, const std::string& source_line) {
    bool run_ok = true;
    INFO("exit code ", b.code, ", log: ", b.log.string());
    CHECK_RUN(b.code == 0, "jsrf.exe exit code ", b.code, ", expected 0 (run-for elapsed)");
    CHECK_RUN(b.log_text.find(source_line) != std::string::npos, "no `", source_line, "` line in the log");
    CHECK_RUN(b.log_text.find("input: port 0 connected") != std::string::npos,
              "no `input: port 0 connected` line in the log");
    // The stage marker: the g_park BGM open, then the two cache-partition reads, each after the one before it.
    size_t next = 0;   // index in b.lines from which the next marker line is searched
    {
        size_t found = b.lines.size();
        for (size_t i = next; i < b.lines.size(); ++i) {
            if (opened(b.lines[i].text, kStageBgmOpen)) {
                found = i;
                break;
            }
        }
        CHECK_RUN(found < b.lines.size(), "no successful open of a path containing ", std::string(kStageBgmOpen),
                  ": New Game was not started");
        if (found < b.lines.size()) {
            MESSAGE(std::string(kStageBgmOpen), " opened at ", b.lines[found].ms, " ms: ", b.lines[found].text);
            next = found + 1;
        }
    }
    for (const char* marker : kStageReads) {
        size_t found = b.lines.size();
        for (size_t i = next; i < b.lines.size(); ++i) {
            if (read_of(b.lines[i].text, marker)) {
                found = i;
                break;
            }
        }
        CHECK_RUN(found < b.lines.size(), "no read of a path containing ", std::string(marker),
                  " after the previous stage marker line: the stage was not entered");
        if (found < b.lines.size()) {
            MESSAGE(std::string(marker), " first read at ", b.lines[found].ms, " ms: ", b.lines[found].text);
            next = found + 1;
        }
    }
    uint64_t title_ms = 0;
    for (const LogLine& l : b.lines) {
        const std::string path = title_open(l.text);
        if (!path.empty() && is_title_file(path)) {
            title_ms = l.ms;
            break;
        }
    }
    CHECK_RUN(title_ms != 0, "no Title*.dat open in the log");
    bool ended_by_run_for = false;
    int pacing_lines = 0;
    for (const LogLine& l : b.lines) {
        CHECK_RUN(l.text.rfind("TRAP ", 0) != 0, "the game trapped: ", l.text);
        CHECK_RUN(l.text.find("CRASH") == std::string::npos, "the host reported a crash: ", l.text);
        if (l.text == "run-for elapsed") ended_by_run_for = true;
        unsigned long long n = 0;
        double fps = 0, drift = 0;
        // The host's own format string; sscanf_s needs no size arguments for numbers, and keeps /W4 quiet.
        if (sscanf_s(l.text.c_str(), "frame %llu: %lf fps, game QPC drift %lf%%", &n, &fps, &drift) != 3) continue;
        if (title_ms == 0 || l.ms <= title_ms) continue;
        ++pacing_lines;
        // Spec: 59.94 +/- 5%, which is 56.94 to 62.94. (doctest's Approx would add its scale of 1 to the bound.)
        CHECK_RUN(std::abs(fps - 59.94) <= 0.05 * 59.94, "pacing ", fps, " fps is outside 59.94 +/- 5%: ", l.text);
        CHECK_RUN(std::abs(drift) <= 1.0, "game QPC drift ", drift, "% is beyond 1%: ", l.text);
    }
    CHECK_RUN(ended_by_run_for, "no `run-for elapsed` line: the run did not end by --run-for");
    CHECK_RUN(pacing_lines > 0, "no pacing line after the title open");
    MESSAGE("title at ", title_ms, " ms, ", pacing_lines, " pacing lines after it");
    return run_ok;
}

// A passing boot's log is deleted; a failing one's is kept and named.
void keep_log_if_failed(const Boot& b, bool ok, const std::string& label) {
    if (ok) {
        std::error_code ec;
        fs::remove(b.log, ec);
    } else {
        MESSAGE(label, " failed: its log is kept at ", b.log.string());
    }
}

std::string describe(const std::vector<host::input::ScriptLine>& changes) {
    std::string text;
    for (const host::input::ScriptLine& line : changes) text += "\n  " + host::input::format_line(line);
    return text;
}

std::wstring script_option(const fs::path& script) {
    return L"--input-script \"" + script.wstring() + L"\"";
}

}  // namespace

TEST_CASE("input: the New Game script enters the GG's Garage on 5 fresh runs (spec M4a criterion 1)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path script = new_game_script();
    REQUIRE_MESSAGE(fs::is_regular_file(script), script.string(), " is missing");
    for (int run_index = 0; run_index < 5; ++run_index) {
        INFO("run ", run_index);
        const Boot b = boot(xbe, "jsrf_input_run" + std::to_string(run_index), script_option(script));
        const bool ok = check_stage_boot(b, "input: source script " + script.string());
        keep_log_if_failed(b, ok, "run " + std::to_string(run_index));
    }
}

TEST_CASE("input: a recording of the script and an unplug holds its changes and replays to the same stage (spec M4a criterion 2)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path script = write_hotplug_script();
    const fs::path recording = unique_temp_path("jsrf_input_recording").replace_extension(".txt");
    std::error_code ec;
    fs::remove(recording, ec);

    const Boot recorded = boot(xbe, "jsrf_input_record",
                               script_option(script) + L" --record \"" + recording.wstring() + L"\"");
    bool run_ok = check_stage_boot(recorded, "input: source script " + script.string());
    CHECK_RUN(recorded.log_text.find("input: recording to " + recording.string()) != std::string::npos,
              "no `input: recording to` line in the log");
    // The game saw the unplug: xapi logs the port's change when the game asks for the connected devices.
    CHECK_RUN(recorded.log_text.find("input: port 1 disconnected") != std::string::npos,
              "no `input: port 1 disconnected` line in the log: the game did not see the unplug");
    keep_log_if_failed(recorded, run_ok, "the recording run");

    // Criterion 2: the recording's changes are exactly the script's (same poll index, port and state; ruling R4).
    std::string err;
    const std::optional<host::input::Script> script_lines = host::input::parse_script(read_all(script), err);
    REQUIRE_MESSAGE(script_lines, script.string(), ": ", err);
    const std::optional<host::input::Script> recorded_lines = host::input::parse_script(read_all(recording), err);
    REQUIRE_MESSAGE(recorded_lines, "the recording ", recording.string(), ": ", err);
    const std::vector<host::input::ScriptLine> expected = host::input::normalized_changes(*script_lines);
    const std::vector<host::input::ScriptLine> actual = host::input::normalized_changes(*recorded_lines);
    INFO("script changes:", describe(expected), "\nrecorded changes:", describe(actual));
    CHECK(actual == expected);
    // The unplug is in the recording itself, not only in the normalised comparison (plan ruling R4: a `disconnect` line).
    const std::string recording_text = read_all(recording);
    CHECK_MESSAGE(recording_text.find("1 disconnect") != std::string::npos,
                  "the recording holds no `disconnect` line for port 1");

    // ... and playing the recording back reaches the same stage.
    const Boot replayed = boot(xbe, "jsrf_input_replay", script_option(recording));
    const bool replay_ok = check_stage_boot(replayed, "input: source script " + recording.string());
    keep_log_if_failed(replayed, replay_ok, "the replay run");
    if (replay_ok && actual == expected) {
        fs::remove(recording, ec);
        fs::remove(script, ec);
    } else {
        MESSAGE("the recording is kept at ", recording.string(), " and the script at ", script.string());
    }
}
