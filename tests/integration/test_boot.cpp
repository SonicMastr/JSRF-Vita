#include <doctest/doctest.h>
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// How long each title-path boot runs (--run-for), in seconds, counted from the start of the game's entry thread, which
// begins after the log does (README, "Running"). Spec M3b §5.2 sizes the run to reach presented frame 3000, the first
// `d3d: draws` line that counts title draws:
// - xd3d8 logs `d3d: draws` at every 600th presented frame (600, 1200, ..., 3000). The title starts at frame 2462
//   (survey §1), so frame 3000's line is the first that covers title frames;
// - frame n is presented about 0.97 + n / 59.94 s after the log starts (M3a trap-loop note §3: the frame 601 pacing
//   line at about 11 s, frame 3001's at about 51 s). Frame 3000 comes at about 51.0 s; at the slowest pacing that
//   criterion 3 allows (59.94 - 5% = 56.94 fps) at 0.97 + 3000 / 56.94 = 53.7 s;
// - 60 s leaves at least 6 s after frame 3000, and covers the last probe (frame 2850, about 48.5 s).
// tests/CMakeLists.txt derives the ctest TIMEOUT from this number; change both together.
constexpr unsigned kRunForSeconds = 60;

// The frames read back with --probe-frames, and what each must show (spec M3b §1 criteria 1 and 2). The first five are
// the midpoints of the boot phases (survey §1: logos 9-370, 371-733, 734-1096, 1097-1459, warning 1460-2422), the last
// three title frames after 2600. `clear` is the phase's clear colour as the probe line prints it (survey §1, confirmed
// frame range by frame range in the M3a trap-loop note, "A real window").
struct ProbeExpectation {
    uint64_t frame;
    double min_differs_percent;
    const char* clear;
    const char* phase;
};
constexpr ProbeExpectation kProbes[] = {
    {190, 2.0, "000000", "logo 1"},   {550, 2.0, "ffffff", "logo 2"},    {915, 2.0, "000000", "logo 3"},
    {1280, 2.0, "231f20", "logo 4"},  {1940, 2.0, "000000", "warning"},  {2650, 30.0, "000000", "title"},
    {2750, 30.0, "000000", "title"},  {2850, 30.0, "000000", "title"},
};
constexpr uint64_t kFirstTitleProbe = 2650;
// A probe line may name a slightly later frame than requested when the frame queue dropped the requested one (plan
// Task 3 probes the next executed frame then). 30 frames (half a second) keeps every probe inside its phase: the
// nearest phase end after a probe is 179 frames away (1459 - 1280).
constexpr uint64_t kProbeSlackFrames = 30;

std::string read_all(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

DWORD run(std::wstring cmd, DWORD timeout_ms = 60000) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return 0xFFFFFFFF;
    // A hang (instead of a trap) must fail the test, not stall it forever.
    if (WaitForSingleObject(pi.hProcess, timeout_ms) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 0xDEAD);
        // TerminateProcess is asynchronous; wait until the process is really gone so it no longer holds
        // the log file open when the caller reads or deletes it.
        WaitForSingleObject(pi.hProcess, 5000);
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

// A path under the temp directory that is unique to this test process, so concurrent ctest runs from
// different build trees do not overwrite each other's logs or symbol copies.
fs::path unique_temp_path(const std::string& name) {
    return fs::temp_directory_path() / (name + "_" + std::to_string(GetCurrentProcessId()));
}

// The JSRF_XBE environment variable (the real default.xbe), or "" when unset.
std::string xbe_from_env() {
    // _dupenv_s instead of std::getenv: getenv triggers MSVC C4996 under /W4.
    char* xbe_env = nullptr;
    size_t xbe_len = 0;
    _dupenv_s(&xbe_env, &xbe_len, "JSRF_XBE");
    const std::string xbe = xbe_env ? xbe_env : "";
    free(xbe_env);
    return xbe;
}

}  // namespace

namespace {

// One parsed log line: the "[ms][tid] LEVEL: text" prefix split off.
struct LogLine {
    uint64_t ms = 0;
    std::string text;
};

std::vector<LogLine> parse_log(const std::string& log) {
    std::vector<LogLine> lines;
    std::istringstream in(log);
    std::string raw;
    while (std::getline(in, raw)) {
        if (raw.size() < 3 || raw[0] != '[') continue;
        LogLine l;
        l.ms = std::strtoull(raw.c_str() + 1, nullptr, 10);
        const size_t colon = raw.find(": ");
        l.text = trim(colon == std::string::npos ? raw : raw.substr(colon + 2));
        lines.push_back(l);
    }
    return lines;
}

// The object path of a successful open of a file under the game's D:\Media\Title\, or "". The game opens its files
// through the A:\ alias, which the loader at 0x00025DD0 rewrites to D:, so the open line (io_file.cpp) reads
// `NtCreateFile "\??\D:\Media\Title\LogoE.dat" -> "<host path>": 0x00000000`. The resolved \Device\CdRom0\... path
// appears only on the first-read line, so it is not used here. Opens of the Z: cache copies (the folder itself, files
// that are not there yet) and failed opens do not count.
std::string title_open(const std::string& text) {
    if (text.rfind("NtCreateFile \"", 0) != 0 && text.rfind("NtOpenFile \"", 0) != 0) return {};
    const size_t start = text.find('"') + 1;
    const size_t end = text.find('"', start);
    const std::string path = text.substr(start, end - start);
    const std::string folder = "\\??\\D:\\Media\\Title\\";
    if (path.size() <= folder.size() || path.compare(0, folder.size(), folder) != 0) return {};
    if (text.size() < 10 || text.compare(text.size() - 10, 10, "0x00000000") != 0) return {};
    return path;
}

// Spec M3a section 1 criterion 1's marker: the title loader's first file, Title*.dat (loader at 0x00039410).
bool is_title_file(const std::string& path) {
    const std::string name = path.substr(path.find_last_of('\\') + 1);
    return name.rfind("Title", 0) == 0 && name.size() > 4 && name.compare(name.size() - 4, 4, ".dat") == 0;
}

// One `probe frame` line (spec M3b §4.7).
struct ProbeLine {
    uint64_t frame = 0;
    double differs_percent = 0;
    std::string clear;   // rrggbb, lower case
    unsigned colours = 0;
    std::string text;    // the whole line, for failure messages
};

// Parses rhi::format_probe_line's text: "probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours". The line is
// searched for rather than required at the start, so a prefix the host's log callback adds does not matter.
bool parse_probe(const std::string& text, ProbeLine& out) {
    const size_t at = text.find("probe frame ");
    if (at == std::string::npos) return false;
    unsigned long long frame = 0;
    double percent = 0;
    char clear[7] = {};
    unsigned colours = 0;
    // sscanf_s wants the buffer size after a %[ argument; %6[0-9a-f] reads the six hex digits.
    if (sscanf_s(text.c_str() + at, "probe frame %llu: %lf%% differs from clear %6[0-9a-f], %u colours", &frame,
                 &percent, clear, unsigned(sizeof clear), &colours) != 4)
        return false;
    out.frame = frame;
    out.differs_percent = percent;
    out.clear = clear;
    out.colours = colours;
    out.text = text;
    return true;
}

// One `d3d: draws` line (spec M3b §4.3 "Counters"): executed and skipped draws, and how many of the skips had reason
// "range", the only reason criterion 2 allows at the title.
struct DrawStatsLine {
    uint64_t executed = 0;
    uint64_t skipped = 0;
    uint64_t range = 0;
};

bool parse_draw_stats(const std::string& text, DrawStatsLine& out) {
    if (text.rfind("d3d: draws ", 0) != 0) return false;
    unsigned long long executed = 0, skipped = 0;
    if (sscanf_s(text.c_str(), "d3d: draws %llu executed, %llu skipped", &executed, &skipped) != 2) return false;
    out.executed = executed;
    out.skipped = skipped;
    // Reasons are listed as "<reason>: <n>" only when nonzero, so a missing "range: " means 0 (xd3d8 format_draw_stats).
    const size_t range = text.find("range: ");
    out.range = range == std::string::npos ? 0 : std::strtoull(text.c_str() + range + 7, nullptr, 10);
    return true;
}

}  // namespace

// CHECK_MESSAGE that also records the failure in `run_ok`, a variable of the enclosing test (a run that fails keeps
// its log). `condition_holds` is only a name for the evaluated condition.
#define CHECK_RUN(condition, ...)                    \
    do {                                             \
        const bool condition_holds = (condition);    \
        if (!condition_holds) run_ok = false;        \
        CHECK_MESSAGE(condition_holds, __VA_ARGS__); \
    } while (0)

// Spec M3b §1 criteria 1-3 (and through criterion 3, spec M3a §1 criteria 1-3): five boots, each with a fresh
// --userdata, reach the title on the same path; the probed frames of every boot phase and of the title are drawn, not
// just cleared; the title's `d3d: draws` lines skip nothing but "range"; and nothing traps or crashes, presentation
// keeps 59.94 Hz and the game's clock keeps host time.
TEST_CASE("boot: jsrf.exe draws the logos, the warning and the title the same way on 5 runs and keeps pace") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "title_path.txt";
    std::vector<std::string> expected_path;
    {
        std::istringstream g(read_all(golden));
        for (std::string line; std::getline(g, line);)
            if (!trim(line).empty()) expected_path.push_back(trim(line));
    }
    REQUIRE_MESSAGE(!expected_path.empty(), "tests/golden/title_path.txt is missing or empty");
    std::wstring probe_list;   // "190,550,...,2850"
    for (const ProbeExpectation& e : kProbes) probe_list += (probe_list.empty() ? L"" : L",") + std::to_wstring(e.frame);
    for (int run_index = 0; run_index < 5; ++run_index) {
        // One log per run, so a failing run's log is still there afterwards (its path is in the failure output).
        const fs::path log = unique_temp_path("jsrf_title_run" + std::to_string(run_index)).replace_extension(".log");
        bool run_ok = true;   // cleared by CHECK_RUN below; a run that passes deletes its log, a failing one keeps it
        // Every run gets a fresh, empty --userdata: the guest keeps its cache-partition table in userdata/partition0.bin
        // and formats a partition only when the table has no entry for the title, so a reused folder would make runs
        // after the first differ from the first (spec M2 section 4.5, "Cache-partition setup").
        const fs::path userdata = unique_temp_path("jsrf_title_ud_" + std::to_string(run_index));
        std::error_code ec;
        fs::remove_all(userdata, ec);
        fs::remove(log, ec);
        const std::wstring cmd = L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                                 L"\" --userdata \"" + userdata.wstring() + L"\" --hidden-window --run-for " +
                                 std::to_wstring(kRunForSeconds) + L" --probe-frames " + probe_list + L" --log \"" +
                                 log.wstring() + L"\"";
        const DWORD code = run(cmd, (kRunForSeconds + 60) * 1000);
        const std::string log_text = read_all(log);
        const std::vector<LogLine> lines = parse_log(log_text);
        fs::remove_all(userdata, ec);
        INFO("run ", run_index, ", exit code ", code, ", log: ", log.string());
        CHECK_RUN(code == 0, "jsrf.exe exit code ", code, ", expected 0 (run-for elapsed)");
        // The window and GPU device come up before the entry thread starts (spec M3a section 4.5, plan ruling P4).
        CHECK_RUN(log_text.find("rhi: SDL GPU device direct3d12") != std::string::npos,
                  "no `rhi: SDL GPU device direct3d12` line in the log");
        // Spec M2 criterion 2 (kept as a regression check): XAPI's startup maps D:, T:, U: and Z: before the game runs.
        for (const char* link : {"\"\\??\\D:\" -> \"\\Device\\CdRom0\"",
                                 "\"\\??\\T:\" -> \"\\Device\\Harddisk0\\partition1\\TDATA\\5345000a\"",
                                 "\"\\??\\U:\" -> \"\\Device\\Harddisk0\\partition1\\UDATA\\5345000a\"",
                                 "\"\\??\\Z:\" -> \"\\Device\\Harddisk0\\Partition5\""}) {
            CHECK_RUN(log_text.find(std::string("IoCreateSymbolicLink ") + link + ": 0x00000000") != std::string::npos,
                      "missing or failed link ", link);
        }

        // Criterion 1: the title path, ending at the first Title*.dat open.
        std::vector<std::string> path;
        uint64_t title_ms = 0;
        for (const LogLine& l : lines) {
            const std::string p = title_open(l.text);
            if (p.empty()) continue;
            path.push_back(p);
            if (is_title_file(p)) {
                title_ms = l.ms;
                break;
            }
        }
        {
            std::string joined;
            for (const std::string& p : path) joined += (joined.empty() ? "" : " | ") + p;
            INFO("title path of run ", run_index, ": ", joined);
            CHECK_RUN(path == expected_path, "the title path differs from tests/golden/title_path.txt");
        }
        REQUIRE_MESSAGE(title_ms != 0, "no Title*.dat open in the log (log: ", log.string(), ")");

        // Criterion 2: nothing traps or crashes, the run lasts 20 s past the title, and 1,000 frames are presented by then.
        // The host prints one pacing line every 600 frames, so no line lands exactly on frame 1000 or on the 20 s mark.
        // Instead the first line with n >= 1000 is taken, and frame 1000's time is estimated by walking back from it at
        // the line's own rate: line_ms - (n - 1000) / fps * 1000. That estimate must not be later than title + 20 s.
        uint64_t end_ms = 0;
        bool frame_1000_found = false;
        double frame_1000_ms = 0;
        std::vector<std::pair<double, double>> pacing;   // (fps, drift %) of every pacing line after the title
        for (const LogLine& l : lines) {
            CHECK_RUN(l.text.rfind("TRAP ", 0) != 0, "the game trapped: ", l.text);
            CHECK_RUN(l.text.find("CRASH") == std::string::npos, "the host reported a crash: ", l.text);
            if (l.text == "run-for elapsed") end_ms = l.ms;
            unsigned long long n = 0;
            double fps = 0, drift = 0;
            // The host's own format string; sscanf_s needs no size arguments for numbers, and keeps /W4 quiet.
            if (sscanf_s(l.text.c_str(), "frame %llu: %lf fps, game QPC drift %lf%%", &n, &fps, &drift) != 3) continue;
            if (l.ms > title_ms) pacing.emplace_back(fps, drift);
            if (!frame_1000_found && n >= 1000 && fps > 0) {
                frame_1000_found = true;
                frame_1000_ms = double(l.ms) - double(n - 1000) / fps * 1000.0;
            }
        }
        CHECK_RUN(end_ms >= title_ms + 20'000, "the run ended ", end_ms, " ms in, less than 20 s after the title open at ", title_ms,
                  " ms");
        REQUIRE_MESSAGE(frame_1000_found, "no pacing line at or after frame 1000");
        CHECK_RUN(frame_1000_ms <= double(title_ms) + 20'000.0, "frame 1000 estimated at ", frame_1000_ms,
                  " ms, title at ", title_ms, " ms");
        MESSAGE("run ", run_index, ": title at ", title_ms, " ms, frame 1000 at about ", frame_1000_ms, " ms, ", pacing.size(),
                " pacing lines");

        // Criterion 3: 59.94 Hz +/- 5%, and the game's clock within 1% of host time, on every pacing line after the title.
        REQUIRE_MESSAGE(!pacing.empty(), "no pacing line after the title (log: ", log.string(), ")");
        {
            std::string values;
            for (const auto& [fps, drift] : pacing) values += std::to_string(fps) + " fps / " + std::to_string(drift) + "%; ";
            INFO("pacing lines after the title (fps / game QPC drift): ", values);
            for (const auto& [fps, drift] : pacing) {
                // Spec: 59.94 +/- 5%, which is 56.94 to 62.94. (doctest's Approx would add its scale of 1 to the bound.)
                CHECK_RUN(std::abs(fps - 59.94) <= 0.05 * 59.94, "pacing ", fps, " fps is outside 59.94 +/- 5%");
                CHECK_RUN(std::abs(drift) <= 1.0, "game QPC drift ", drift, "% is beyond 1%");
            }
        }

        // Spec M3b criteria 1 and 2: each probe reports enough pixels that differ from its frame's clear colour, and
        // compares with the clear colour of the phase it should fall in (a check that the boot timeline is where the
        // probes expect it).
        std::vector<ProbeLine> probes;
        size_t first_title_probe_line = lines.size();   // index in `lines` of the first probe at or after frame 2650
        for (size_t i = 0; i < lines.size(); ++i) {
            ProbeLine p;
            if (!parse_probe(lines[i].text, p)) continue;
            probes.push_back(p);
            if (p.frame >= kFirstTitleProbe && first_title_probe_line == lines.size()) first_title_probe_line = i;
        }
        std::string probe_summary;
        for (const ProbeExpectation& e : kProbes) {
            const ProbeLine* found = nullptr;
            for (const ProbeLine& p : probes) {
                if (p.frame >= e.frame && p.frame < e.frame + kProbeSlackFrames) {
                    found = &p;
                    break;
                }
            }
            CHECK_RUN(found != nullptr, "no `probe frame` line for frame ", e.frame, " (", std::string(e.phase), ")");
            if (!found) continue;
            probe_summary += "\n  " + found->text;
            CHECK_RUN(found->differs_percent >= e.min_differs_percent, std::string(e.phase), ": less than ", e.min_differs_percent,
                      "% of pixels differ from the clear colour: ", found->text);
            CHECK_RUN(found->clear == e.clear, std::string(e.phase), ": the probe compared with clear ", found->clear, ", expected ",
                      std::string(e.clear), ": ", found->text);
        }
        MESSAGE("run ", run_index, " probes:", probe_summary);

        // Spec M3b criterion 2: the `d3d: draws` lines logged after the first title probe count title frames (frame
        // 3000's line covers frames up to 3000), and every skip they report must have reason "range" (spec M3b §4.3,
        // "Allowed skips").
        int title_draw_lines = 0;
        for (size_t i = first_title_probe_line; i < lines.size(); ++i) {
            DrawStatsLine d;
            if (!parse_draw_stats(lines[i].text, d)) continue;
            ++title_draw_lines;
            MESSAGE("run ", run_index, ": ", lines[i].text);
            CHECK_RUN(d.executed > 0, "a `d3d: draws` line with no executed draws: ", lines[i].text);
            CHECK_RUN(d.skipped == d.range, "draws skipped for a reason other than \"range\": ", lines[i].text);
        }
        CHECK_RUN(title_draw_lines > 0, "no `d3d: draws` line after the first title probe (frame ", kFirstTitleProbe,
                  "): the run did not reach frame 3000");
#undef CHECK_RUN
        if (run_ok) {
            std::error_code remove_ec;
            fs::remove(log, remove_ec);
        } else {
            MESSAGE("run ", run_index, " failed: its log is kept at ", log.string());
        }
    }
}

TEST_CASE("boot: jsrf.exe refuses to run when a patch site does not match symbols/ (spec §12.2 acceptance)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    // Work on a copy of the committed symbols so the real files are never touched.
    const fs::path symbols_copy = unique_temp_path("jsrf_refusal_symbols");
    const fs::path log = unique_temp_path("jsrf_refusal").replace_extension(".log");
    std::error_code ec;
    fs::remove_all(symbols_copy, ec);
    fs::copy(fs::path(JSRF_SOURCE_DIR) / "symbols", symbols_copy, fs::copy_options::recursive);

    // Flip the first hex digit of the prologue of the first D3D8 redirect=yes row. D3D8 functions are still
    // patched (trapped) under the M2 policy, so the patcher must see the prologue differ from the XBE's bytes.
    // (XAPILIB rows now run natively and are not checked.) Columns: address,name,library,callconv,redirect,prologue.
    const fs::path xdk_csv = symbols_copy / "xdk.csv";
    std::string csv = read_all(xdk_csv);
    size_t prologue_at = std::string::npos;
    for (size_t line = 0; line < csv.size() && prologue_at == std::string::npos;) {
        const size_t end = csv.find('\n', line);
        const std::string text = csv.substr(line, end - line);
        if (text.find(",D3D8,") != std::string::npos && text.find(",yes,") != std::string::npos)
            prologue_at = line + text.rfind(',') + 1;
        line = end == std::string::npos ? csv.size() : end + 1;
    }
    REQUIRE_MESSAGE(prologue_at != std::string::npos, "no D3D8 redirect=yes row in xdk.csv");
    char& digit = csv[prologue_at];
    digit = (digit == '0') ? '1' : '0';
    std::ofstream(xdk_csv, std::ios::binary) << csv;

    fs::remove(log, ec);
    const DWORD code = run(L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                           L"\" --hidden-window --symbols \"" + symbols_copy.wstring() + L"\" --log \"" + log.wstring() + L"\"");
    const std::string text = read_all(log);
    INFO("exit code ", code, ", log:\n", text);
    CHECK(code == 1);
    // One line must carry both the failure and the certificate, so the user can tell which build was refused.
    bool refusal_line_found = false;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        if (line.find("prologue mismatch") != std::string::npos &&
            line.find("title 0x5345000A version 1") != std::string::npos)
            refusal_line_found = true;
    }
    CHECK(refusal_line_found);

    fs::remove_all(symbols_copy, ec);
    fs::remove(log, ec);
}

// Spec M2 §1 criterion 2: \Device\CdRom0 resolves to the --data folder, so a --data folder that does not exist is
// refused before anything runs. The XBE is never read (the check comes first), so this needs no game files.
TEST_CASE("boot: jsrf.exe refuses a --data folder that does not exist") {
    const fs::path missing = unique_temp_path("jsrf_no_such_data_folder");
    const fs::path log = unique_temp_path("jsrf_missing_data").replace_extension(".log");
    std::error_code ec;
    fs::remove_all(missing, ec);
    fs::remove(log, ec);
    const DWORD code = run(L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + (missing / "default.xbe").wstring() +
                           L"\" --hidden-window --data \"" + missing.wstring() + L"\" --log \"" + log.wstring() + L"\"");
    const std::string text = read_all(log);
    INFO("exit code ", code, ", log:\n", text);
    CHECK(code == 1);
    CHECK(text.find("--data folder") != std::string::npos);
    CHECK(text.find(missing.string()) != std::string::npos);   // the message names the folder it could not find
    fs::remove(log, ec);
}

// Spec M2 §7: a crash on a thread created through PsCreateSystemThreadEx must reach the host's crash filter (an M1
// carry-over). Needs no game files, so it always runs.
TEST_CASE("boot: a crash on a guest thread produces a CRASH block") {
    const fs::path log = unique_temp_path("jsrf_crash_probe").replace_extension(".log");
    std::error_code ec;
    fs::remove(log, ec);
    const DWORD code = run(L"\"" + fs::path(JSRF_CRASH_PROBE_EXE).wstring() + L"\" \"" + log.wstring() + L"\"");
    const std::string text = read_all(log);
    INFO("exit code ", code, ", log:\n", text);
    CHECK(code == 0xC0000005);   // EXCEPTION_ACCESS_VIOLATION: the filter lets the process die with the code
    CHECK(text.find("CRASH") != std::string::npos);
    fs::remove(log, ec);
    fs::remove(log.parent_path() / "jsrf_crash_probe.dmp", ec);
}

// Spec M2 §3.1: when the guest asks to return to the firmware, the process must end with exit code 0
// and "guest stopped" in the log even though another guest thread is logging at that moment. Before the fix, boot()
// and main() returned normally, so the CRT's shutdown ran under the running thread (the probe in that mode exited with
// 0xC0000005). Needs no game files, so it always runs.
TEST_CASE("boot: a guest exit request ends the process cleanly while another guest thread is logging") {
    const fs::path log = unique_temp_path("jsrf_exit_probe").replace_extension(".log");
    std::error_code ec;
    for (int i = 0; i < 3; ++i) {
        fs::remove(log, ec);
        const DWORD code = run(L"\"" + fs::path(JSRF_EXIT_PROBE_EXE).wstring() + L"\" \"" + log.wstring() + L"\"");
        const std::string text = read_all(log);
        INFO("run ", i, ", exit code ", code);
        // The probe installs no crash handler, so a crash shows only in the exit code (0xC0000005 in the old mode).
        CHECK(code == 0);
        CHECK(text.find("guest stopped: ") != std::string::npos);
        // The probe's static object logs from its destructor, which only the CRT's shutdown runs: ExitProcess skips it.
        CHECK(text.find("CRT static destructors ran") == std::string::npos);
    }
    fs::remove(log, ec);
}
