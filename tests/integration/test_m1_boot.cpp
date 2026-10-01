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
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) {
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

TEST_CASE("M1: jsrf.exe reaches the same first trap on 5 consecutive runs") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "m1_first_trap.txt";
    const std::string expected = fs::exists(golden) ? trim(read_all(golden)) : std::string();
    const fs::path log = unique_temp_path("jsrf_m1_boot").replace_extension(".log");
    for (int i = 0; i < 5; ++i) {
        std::error_code ec;
        fs::remove(log, ec);   // error_code overload: a locked log fails the CHECK instead of throwing
        CHECK_MESSAGE(!ec, "cannot remove ", log.string(), ": ", ec.message());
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
    std::error_code ec;
    fs::remove(log, ec);
}

TEST_CASE("M1: jsrf.exe refuses to run when a patch site does not match symbols/ (spec §12.2 acceptance)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    // Work on a copy of the committed symbols so the real files are never touched.
    const fs::path symbols_copy = unique_temp_path("jsrf_m1_refusal_symbols");
    const fs::path log = unique_temp_path("jsrf_m1_refusal").replace_extension(".log");
    std::error_code ec;
    fs::remove_all(symbols_copy, ec);
    fs::copy(fs::path(JSRF_SOURCE_DIR) / "symbols", symbols_copy, fs::copy_options::recursive);

    // Flip the first hex digit of the prologue of the first redirect=yes row. The prologue is the last
    // column, so it starts right after ",yes,". The patcher must see it differ from the XBE's bytes.
    const fs::path xdk_csv = symbols_copy / "xdk.csv";
    std::string csv = read_all(xdk_csv);
    const size_t row = csv.find(",yes,");
    REQUIRE_MESSAGE(row != std::string::npos, "no redirect=yes row in xdk.csv");
    char& digit = csv[row + 5];
    digit = (digit == '0') ? '1' : '0';
    std::ofstream(xdk_csv, std::ios::binary) << csv;

    fs::remove(log, ec);
    const DWORD code = run(L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                           L"\" --symbols \"" + symbols_copy.wstring() + L"\" --log \"" + log.wstring() + L"\"");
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
