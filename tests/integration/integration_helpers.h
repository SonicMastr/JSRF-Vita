#pragma once
// Helpers the integration tests share (test_boot.cpp, test_input.cpp, test_lockstep.cpp): running jsrf.exe, reading its
// log, finding the title-file open, the New Game stage marker and the pacing check, and CHECK_RUN. The first group was
// moved unchanged from test_boot.cpp for M4a (plan ruling R11); the stage marker and the pacing check came from
// test_input.cpp for M4b (plan Task 8).
#include <doctest/doctest.h>
#include <windows.h>

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace integration {

inline std::string read_all(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

inline std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

inline DWORD run(std::wstring cmd, DWORD timeout_ms = 60000) {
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
inline std::filesystem::path unique_temp_path(const std::string& name) {
    return std::filesystem::temp_directory_path() / (name + "_" + std::to_string(GetCurrentProcessId()));
}

// The JSRF_XBE environment variable (the real default.xbe), or "" when unset.
inline std::string xbe_from_env() {
    // _dupenv_s instead of std::getenv: getenv triggers MSVC C4996 under /W4.
    char* xbe_env = nullptr;
    size_t xbe_len = 0;
    _dupenv_s(&xbe_env, &xbe_len, "JSRF_XBE");
    const std::string xbe = xbe_env ? xbe_env : "";
    free(xbe_env);
    return xbe;
}

// One parsed log line: the "[ms][tid] LEVEL: text" prefix split off.
struct LogLine {
    uint64_t ms = 0;
    std::string text;
};

inline std::vector<LogLine> parse_log(const std::string& log) {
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
inline std::string title_open(const std::string& text) {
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
inline bool is_title_file(const std::string& path) {
    const std::string name = path.substr(path.find_last_of('\\') + 1);
    return name.rfind("Title", 0) == 0 && name.size() > 4 && name.compare(name.size() - 4, 4, ".dat") == 0;
}

inline std::string lower(std::string s) {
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
inline bool opened(const std::string& text, const char* marker) {
    if (text.rfind("NtCreateFile \"", 0) != 0 && text.rfind("NtOpenFile \"", 0) != 0) return false;
    if (text.size() < 10 || text.compare(text.size() - 10, 10, "0x00000000") != 0) return false;
    return lower(text).find(marker) != std::string::npos;
}

// The kernel's `NtReadFile "<path>": first read of ...` line for a path containing `marker`.
inline bool read_of(const std::string& text, const char* marker) {
    return text.rfind("NtReadFile \"", 0) == 0 && lower(text).find(marker) != std::string::npos;
}

// Spec M4a §1 criterion 1's stage marker (the g_park BGM open, then the two cache-partition reads, in this order): true
// if the lines hold it; otherwise `why` says which part is missing.
inline bool stage_entered(const std::vector<LogLine>& lines, std::string& why) {
    size_t next = 0;
    bool found = false;
    for (size_t i = 0; i < lines.size() && !found; ++i) {
        if (opened(lines[i].text, kStageBgmOpen)) {
            found = true;
            next = i + 1;
        }
    }
    if (!found) {
        why = std::string("no successful open of a path containing ") + kStageBgmOpen + ": New Game was not started";
        return false;
    }
    for (const char* marker : kStageReads) {
        found = false;
        for (size_t i = next; i < lines.size() && !found; ++i) {
            if (read_of(lines[i].text, marker)) {
                found = true;
                next = i + 1;
            }
        }
        if (!found) {
            why = std::string("no read of a path containing ") + marker + " after the previous stage marker line";
            return false;
        }
    }
    return true;
}

// The M3a/M3b pacing check (plan M4a ruling R12): every `frame <n>: <fps> fps, game QPC drift <d>%` line after
// `title_ms` must read 59.94 fps +/- 5% and a drift within 1%. Returns the number of lines checked; each failing line is
// reported through CHECK_MESSAGE and sets `ok` to false.
inline int check_title_pacing(const std::vector<LogLine>& lines, uint64_t title_ms, bool& ok) {
    int checked = 0;
    for (const LogLine& l : lines) {
        unsigned long long n = 0;
        double fps = 0, drift = 0;
        // The host's own format string; sscanf_s needs no size arguments for numbers, and keeps /W4 quiet.
        if (sscanf_s(l.text.c_str(), "frame %llu: %lf fps, game QPC drift %lf%%", &n, &fps, &drift) != 3) continue;
        if (title_ms == 0 || l.ms <= title_ms) continue;
        ++checked;
        // Spec: 59.94 +/- 5%, which is 56.94 to 62.94. (doctest's Approx would add its scale of 1 to the bound.)
        const bool fps_ok = std::abs(fps - 59.94) <= 0.05 * 59.94;
        const bool drift_ok = std::abs(drift) <= 1.0;
        ok = ok && fps_ok && drift_ok;
        CHECK_MESSAGE(fps_ok, "pacing ", fps, " fps is outside 59.94 +/- 5%: ", l.text);
        CHECK_MESSAGE(drift_ok, "game QPC drift ", drift, "% is beyond 1%: ", l.text);
    }
    return checked;
}

}  // namespace integration

// CHECK_MESSAGE that also records the failure in `run_ok`, a variable of the enclosing scope (a run that fails keeps
// its log). `condition_holds` is only a name for the evaluated condition.
#define CHECK_RUN(condition, ...)                    \
    do {                                             \
        const bool condition_holds = (condition);    \
        if (!condition_holds) run_ok = false;        \
        CHECK_MESSAGE(condition_holds, __VA_ARGS__); \
    } while (0)
