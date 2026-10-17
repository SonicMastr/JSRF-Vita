#pragma once
// The psp2cgc compile check of the M17 Cg emitters (plan Tasks 16-20). Every test that uses it passes on a machine
// without the PSP2 SDK: psp2cgc_path() is empty unless the environment variable JSRF_PSP2CGC names an existing
// psp2cgc executable (the pinned SDK 3.5.0 build 13276 is <PSP2 SDK>/host_tools/bin/psp2cgc.exe), and
// compile_cg() then returns ran == false so the test can say it skipped.
//
// psp2cgc's usage is `psp2cgc [options] -profile <name> input.cg`: profiles sce_vp_psp2 and sce_fp_psp2, -O<0-4>
// (default 3), -nofastmath, -fastprecision, -o <file>.
#include <atomic>
#include <cctype>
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
    // compile_cg(..., analyse = true) only: the output of `psp2shaderperf -disasm` on the compiled program (empty
    // when psp2shaderperf.exe is not beside psp2cgc.exe or failed). parse_perf() reads it.
    std::string perf;
};

// What bank verification (tools/gxmbank/gxmbank.py parse_shaderperf) reads from the psp2shaderperf output: the cost
// line, the execution mode and the number of `br` instructions of the primary program.
struct ShaderPerf {
    bool parsed = false;
    double cycles = 0.0;
    std::string mode;      // "parallel" or "per-instance" (as psp2shaderperf spells the lower-cased word)
    int branches = 0;      // `br` instructions in the primary program
    int temps = 0;
};

inline ShaderPerf parse_perf(const std::string& text) {
    ShaderPerf perf;
    const auto cost_at = text.find("Total estimated cost:");
    if (cost_at == std::string::npos) return perf;
    // "Total estimated cost: 28.5 cycles, parallel mode"
    const auto line_end = text.find('\n', cost_at);
    std::istringstream cost(text.substr(cost_at + 21, line_end == std::string::npos ? std::string::npos : line_end - cost_at - 21));
    std::string cycles_word;
    cost >> perf.cycles >> cycles_word >> perf.mode;
    perf.parsed = !perf.mode.empty();
    bool primary = false;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        const auto first = line.find_first_not_of(" \t\r");
        const std::string stripped = first == std::string::npos ? std::string() : line.substr(first);
        if (stripped.rfind("Primary program:", 0) == 0) { primary = true; continue; }
        if (stripped.rfind("Secondary program:", 0) == 0 || stripped.rfind("High level analysis:", 0) == 0) {
            primary = false;
            continue;
        }
        if (stripped.rfind("Register count:", 0) == 0) {
            const auto temps_at = stripped.find("PAs,");
            if (temps_at != std::string::npos) perf.temps = std::atoi(stripped.c_str() + temps_at + 4);
            continue;
        }
        if (!primary) continue;
        // " 3 : !p0 br              #4", "#4 : !p0 br ...", " 33:     +rcp.f32 ..." : an optional '#', the index, ':',
        // an optional '+', an optional predicate "p0" / "!p0", then the mnemonic.
        size_t at = stripped[0] == '#' ? 1 : 0;
        const size_t digits = at;
        while (at < stripped.size() && std::isdigit(static_cast<unsigned char>(stripped[at]))) ++at;
        if (at == digits) continue;
        while (at < stripped.size() && stripped[at] == ' ') ++at;
        if (at >= stripped.size() || stripped[at] != ':') continue;
        ++at;
        while (at < stripped.size() && (stripped[at] == ' ' || stripped[at] == '+')) ++at;
        size_t predicate = at;
        if (predicate < stripped.size() && stripped[predicate] == '!') ++predicate;
        if (predicate + 1 < stripped.size() && stripped[predicate] == 'p' &&
            std::isdigit(static_cast<unsigned char>(stripped[predicate + 1]))) {
            at = predicate + 2;
            while (at < stripped.size() && stripped[at] == ' ') ++at;
        }
        size_t end = at;
        while (end < stripped.size() && (std::islower(static_cast<unsigned char>(stripped[end])) ||
                                         std::isdigit(static_cast<unsigned char>(stripped[end])) ||
                                         stripped[end] == '_' || stripped[end] == '.'))
            ++end;
        if (stripped.compare(at, end - at, "br") == 0) ++perf.branches;
    }
    return perf;
}

// Compiles `source` with `psp2cgc <options> -profile <profile> -o <tmp>.gxp <tmp>.cg` in a fresh folder under the
// system temporary directory, which is removed afterwards.
inline CgCompile compile_cg(const std::string& source, const std::string& profile,
                            const std::vector<std::string>& options = {}, bool analyse = false) {
    CgCompile result;
    const std::string compiler = psp2cgc_path();
    if (compiler.empty()) return result;
    result.ran = true;

    namespace fs = std::filesystem;
    static std::atomic<unsigned> counter{0};
    std::error_code error;
    // The folder is claimed with create_directory, which fails when the name exists: two test processes (two presets,
    // or two worktrees) compiling the same source would otherwise pick the same name and overwrite each other's files.
    const fs::path temp = fs::temp_directory_path(error);
    const std::string stem = "jsrf-cgc-" + std::to_string(std::hash<std::string>{}(source)) + "-";
    fs::path folder;
    for (;;) {
        folder = temp / (stem + std::to_string(counter++));
        if (fs::create_directory(folder, error)) break;
        if (error) {
            result.output = "cannot create a folder under " + temp.string() + ": " + error.message();
            return result;
        }
    }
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
    if (result.ok && analyse) {
        // psp2shaderperf.exe ships beside psp2cgc.exe. It hangs on the strict NV2A programs (gxmbank.py), so only the
        // programs that must be branch-free are analysed.
        const fs::path perf_tool = fs::path(compiler).parent_path() / "psp2shaderperf.exe";
        if (fs::is_regular_file(perf_tool, error)) {
            const fs::path perf_log = folder / "perf.log";
            std::string perf_command = "\"" + perf_tool.string() + "\" -disasm \"" + binary.string() + "\" > \"" +
                                       perf_log.string() + "\" 2>&1";
#ifdef _WIN32
            perf_command = "\"" + perf_command + "\"";
#endif
            if (std::system(perf_command.c_str()) == 0) {
                std::ostringstream perf_text;
                perf_text << std::ifstream(perf_log, std::ios::binary).rdbuf();
                result.perf = perf_text.str();
            }
        }
    }
    fs::remove_all(folder, error);
    return result;
}

}  // namespace test_support
