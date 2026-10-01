#include <doctest/doctest.h>
#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {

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

// The log text from "TRAP " to the end of that line (drops the "[ms][tid] ERROR: " prefix).
std::string first_trap_line(const std::string& log) {
    const auto pos = log.find("TRAP ");
    if (pos == std::string::npos) return {};
    return trim(log.substr(pos, log.find('\n', pos) - pos));
}

DWORD run(std::wstring cmd) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return 0xFFFFFFFF;
    // A hang (instead of a trap) must fail the test, not stall it forever.
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 0xDEAD);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

}  // namespace

TEST_CASE("M1: jsrf.exe reaches the same first trap on 5 consecutive runs") {
    // _dupenv_s instead of std::getenv: getenv triggers MSVC C4996 under /W4.
    char* xbe_env = nullptr;
    size_t xbe_len = 0;
    _dupenv_s(&xbe_env, &xbe_len, "JSRF_XBE");
    const std::string xbe = xbe_env ? xbe_env : "";
    free(xbe_env);
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "m1_first_trap.txt";
    const std::string expected = fs::exists(golden) ? trim(read_all(golden)) : std::string();
    const fs::path log = fs::temp_directory_path() / "jsrf_m1_boot.log";
    for (int i = 0; i < 5; ++i) {
        fs::remove(log);
        const DWORD code = run(L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                               L"\" --log \"" + log.wstring() + L"\"");
        const std::string text = read_all(log);
        const std::string line = first_trap_line(text);
        INFO("run ", i, ", exit code ", code, ", log:\n", text);
        CHECK(text.find("CRASH") == std::string::npos);
        CHECK(code == 0x7A);
        REQUIRE_MESSAGE(!expected.empty(), "tests/golden/m1_first_trap.txt is missing; first trap line was: ", line);
        CHECK(line == expected);
    }
}
