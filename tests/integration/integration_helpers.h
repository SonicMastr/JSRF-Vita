#pragma once
// Helpers the integration tests share (test_boot.cpp, test_input.cpp): running jsrf.exe, reading its log, finding the
// title-file open, and CHECK_RUN. Moved unchanged from test_boot.cpp for M4a (plan ruling R11).
#include <doctest/doctest.h>
#include <windows.h>

#include <cstdint>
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

}  // namespace integration

// CHECK_MESSAGE that also records the failure in `run_ok`, a variable of the enclosing scope (a run that fails keeps
// its log). `condition_holds` is only a name for the evaluated condition.
#define CHECK_RUN(condition, ...)                    \
    do {                                             \
        const bool condition_holds = (condition);    \
        if (!condition_holds) run_ok = false;        \
        CHECK_MESSAGE(condition_holds, __VA_ARGS__); \
    } while (0)
