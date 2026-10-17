#pragma once
// The psp2cgc compile check of the M17 Cg emitters (plan Tasks 16-20). Every test that uses it passes on a machine
// without the PSP2 SDK: psp2cgc_path() is empty unless the environment variable JSRF_PSP2CGC names an existing
// psp2cgc executable (the pinned SDK 3.5.0 build 13276 is <PSP2 SDK>/host_tools/bin/psp2cgc.exe), and
// compile_cg() then returns ran == false so the test can say it skipped.
//
// psp2cgc's usage is `psp2cgc [options] -profile <name> input.cg`: profiles sce_vp_psp2 and sce_fp_psp2, -O<0-4>
// (default 3), -nofastmath, -fastprecision, -o <file>.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace test_support {

inline std::string psp2cgc_path() {
#ifdef _MSC_VER
    // _dupenv_s instead of std::getenv: getenv triggers MSVC C4996 under /W4.
    char* value = nullptr;
    size_t length = 0;
    _dupenv_s(&value, &length, "JSRF_PSP2CGC");
    const std::string path = value ? value : "";
    free(value);
#else
    const char* value = std::getenv("JSRF_PSP2CGC");
    const std::string path = value ? value : "";
#endif
    std::error_code error;
    return !path.empty() && std::filesystem::is_regular_file(path, error) ? path : std::string();
}

struct CgCompile {
    bool ran = false;      // false: no compiler (JSRF_PSP2CGC unset or missing); the check is skipped
    bool ok = false;       // the compiler exited 0 and wrote a non-empty .gxp
    std::string output;    // the compiler's stdout and stderr, for the failure message
};

// Compiles `source` with `psp2cgc <options> -profile <profile> -o <tmp>.gxp <tmp>.cg` in a fresh folder under the
// system temporary directory, which is removed afterwards.
inline CgCompile compile_cg(const std::string& source, const std::string& profile,
                            const std::vector<std::string>& options = {}) {
    CgCompile result;
    const std::string compiler = psp2cgc_path();
    if (compiler.empty()) return result;
    result.ran = true;

    namespace fs = std::filesystem;
    static std::atomic<unsigned> counter{0};
    std::error_code error;
    const fs::path folder = fs::temp_directory_path(error) /
        ("jsrf-cgc-" + std::to_string(std::hash<std::string>{}(source)) + "-" + std::to_string(counter++));
    fs::create_directories(folder, error);
    const fs::path input = folder / "program.cg";
    const fs::path binary = folder / "program.gxp";
    const fs::path log = folder / "compile.log";
    { std::ofstream(input, std::ios::binary) << source; }

    std::string command = "\"" + compiler + "\"";
    for (const std::string& option : options) command += " " + option;
    command += " -profile " + profile + " -o \"" + binary.string() + "\" \"" + input.string() + "\" > \"" +
               log.string() + "\" 2>&1";
#ifdef _WIN32
    // std::system runs `cmd /c <command>`, which strips the first and last quote of a command that starts with one;
    // an extra pair around the whole command keeps the quoted paths intact.
    command = "\"" + command + "\"";
#endif
    const int status = std::system(command.c_str());

    std::ostringstream text;
    text << std::ifstream(log, std::ios::binary).rdbuf();
    result.output = text.str();
    result.ok = status == 0 && fs::is_regular_file(binary, error) && fs::file_size(binary, error) > 0;
    fs::remove_all(folder, error);
    return result;
}

}  // namespace test_support
