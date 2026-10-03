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

// tests/golden/boot_frontier.txt holds either the first TRAP line the boot stops at ("TRAP xdk ..."), or, once the boot
// no longer traps, "RUN-FOR <seconds>": the boot is then run with --run-for and must end by itself with exit code 0.
TEST_CASE("boot: jsrf.exe reaches the same frontier on 5 consecutive runs") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "boot_frontier.txt";
    const std::string expected = fs::exists(golden) ? trim(read_all(golden)) : std::string();
    const bool expect_trap = expected.rfind("TRAP ", 0) == 0;
    std::wstring run_for_argument;   // only when the boot no longer traps
    if (!expect_trap && expected.rfind("RUN-FOR ", 0) == 0)
        run_for_argument = L" --run-for " + std::to_wstring(std::stoul(expected.substr(8)));
    const fs::path log = unique_temp_path("jsrf_boot").replace_extension(".log");
    // Every run gets a fresh, empty --userdata: the guest keeps its cache-partition table in userdata/partition0.bin
    // and formats a partition only when the table has no entry for the title, so a reused folder would make runs after
    // the first differ from the first (spec M2 §4.5, "Cache-partition setup").
    const fs::path userdata = unique_temp_path("jsrf_boot_userdata");
    for (int i = 0; i < 5; ++i) {
        std::error_code ec;
        fs::remove(log, ec);   // error_code overload: a locked log fails the CHECK instead of throwing
        CHECK_MESSAGE(!ec, "cannot remove ", log.string(), ": ", ec.message());
        fs::remove_all(userdata, ec);
        CHECK_MESSAGE(!ec, "cannot remove ", userdata.string(), ": ", ec.message());
        const DWORD code = run(L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                               L"\" --hidden-window --userdata \"" + userdata.wstring() + L"\" --log \"" + log.wstring() + L"\"" +
                               run_for_argument);
        const std::string text = read_all(log);
        const std::string line = first_trap_line(text);
        INFO("run ", i, ", exit code ", code, ", log:\n", text);
        CHECK(text.find("CRASH") == std::string::npos);
        CHECK(code == (expect_trap ? 0x7A : 0));
        // The window and GPU device come up before the entry thread starts (spec M3a §4.5, plan ruling P4).
        CHECK(text.find("rhi: SDL GPU device ") != std::string::npos);
        REQUIRE_MESSAGE(!expected.empty(), "tests/golden/boot_frontier.txt is missing; first trap line was: ", line);
        if (expect_trap) {
            CHECK(line == expected);
        } else {
            // No trap: the run ends because --run-for elapsed (exit code 0 above), with the game still running.
            CHECK_MESSAGE(line.empty(), "unexpected trap: ", line);
            CHECK(text.find("run-for elapsed") != std::string::npos);
        }
        // Exit criterion 2 (as amended in spec M2 section 1). XAPI's startup maps D: to the disc device (which resolves
        // to the --data folder; the host refuses a missing one, see the refusal test below), and mounts the title's
        // save folders and the utility drive on the hard disk after real file I/O under --userdata. The first
        // D:\Media read is D:\Media\Font\TNRoman.bin (0x0005F426 in FUN_0005F350), which the game opens only after
        // the device-creation call at 0x0005F3FC that reaches Direct3D_CreateDevice, so it belongs to M3.
        for (const char* link : {"\"\\??\\D:\" -> \"\\Device\\CdRom0\"",
                                 "\"\\??\\T:\" -> \"\\Device\\Harddisk0\\partition1\\TDATA\\5345000a\"",
                                 "\"\\??\\U:\" -> \"\\Device\\Harddisk0\\partition1\\UDATA\\5345000a\"",
                                 "\"\\??\\Z:\" -> \"\\Device\\Harddisk0\\Partition5\""}) {
            CHECK_MESSAGE(text.find(std::string("IoCreateSymbolicLink ") + link + ": 0x00000000") != std::string::npos,
                          "missing or failed link ", link);
        }
        // Exit criterion 3: at most one trap (the frontier), and no crash (CRASH is checked above).
        CHECK(text.find("TRAP ") == text.rfind("TRAP "));
    }
    std::error_code ec;
    fs::remove(log, ec);
    fs::remove_all(userdata, ec);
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
