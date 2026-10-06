// Spec M7 §1 criteria 2 and 5 (integration_diff): the planted bad replacement, planted_rng_next_unit (multiplier
// 0x56), is caught twice. A/B mode stops the run that enables it with exit code 5, and tools/bisect_replacements.py,
// given a pristine run's hash log, names it among the real replacements. The real replacements pass both checks: a run
// with them matches the pristine run's hash log past frame 4000, and an A/B run that compares every call of the RNG
// runs to its end. Every run is deterministic and unpaced, from its own copy of the warm snapshot
// (deterministic_run.h). Needs JSRF_XBE.
#include <doctest/doctest.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>

#include "deterministic_run.h"
#include "integration_helpers.h"
#include "lockstep/hash_log.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

constexpr const char* kModeLine = "lockstep: deterministic mode, unpaced";
// Criterion 5: the real replacements must match the pristine run to this frame (at least).
constexpr size_t kCompareFrames = 4000;
// The bisection's runs: the planted replacement diverges at frame 2161 (about 36 virtual seconds in; found while
// writing M7 Task 1), so 60 virtual seconds is enough, and halves the time of each matching run.
constexpr unsigned kBisectVirtualSeconds = 60;
// The A/B run of the real replacements compares every call, which makes it several times slower than a plain run.
constexpr unsigned kAbVirtualSeconds = 60;

// The count after `name ` in the A/B summary line ("A/B: <n> comparisons (rng_seed 2, ...)"), or -1.
long comparisons_of(const std::string& log, const std::string& name) {
    const size_t line = log.find("A/B: ");
    if (line == std::string::npos) return -1;
    const size_t at = log.find(name + " ", log.find('(', line));
    if (at == std::string::npos) return -1;
    return std::strtol(log.c_str() + at + name.size() + 1, nullptr, 10);
}

fs::path write_file(const std::string& name, const std::string& text) {
    const fs::path file = unique_temp_path(name).replace_extension(".txt");
    std::ofstream(file, std::ios::binary) << text;
    return file;
}

// Runs tools/bisect_replacements.py and returns (exit code, last output line).
std::pair<int, std::string> bisect(const std::string& xbe, const fs::path& reference, const fs::path& suspects,
                                   const fs::path& log) {
    const fs::path tool = fs::path(JSRF_SOURCE_DIR) / "tools" / "bisect_replacements.py";
    const std::wstring game = quote_path(JSRF_HOST_EXE) + L" --xbe " + quote_path(xbe) +
                              L" --hidden-window --mute --deterministic --unpaced --run-for " +
                              std::to_wstring(kBisectVirtualSeconds) + L" --input-script " +
                              quote_path(script_path("new_game.txt")) + L" --log " + quote_path(log);
    // _wpopen runs the line through cmd.exe, which strips one pair of outer quotes: hence the extra pair.
    const std::wstring cmd = L"\"" + quote_path(fs::path(JSRF_PYTHON)) + L" " + quote_path(tool) + L" --reference " +
                             quote_path(reference) + L" --suspects " + quote_path(suspects) + L" --snapshot " +
                             quote_path(warm_snapshot(xbe)) + L" -- " + game + L"\"";
    FILE* pipe = _wpopen(cmd.c_str(), L"rt");
    REQUIRE(pipe != nullptr);
    char buffer[512] = {};
    std::string last;
    while (std::fgets(buffer, sizeof buffer, pipe)) {
        last = trim(buffer);
        MESSAGE("bisect: ", last);
    }
    return {_pclose(pipe), last};
}

}  // namespace

TEST_CASE("diff: the planted bad rng_next_unit is caught by A/B and by bisection, and the real replacements match a "
          "pristine run (spec M7 criterion 5)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const std::wstring script = L"--input-script " + quote_path(script_path("new_game.txt"));

    // The pristine reference: no replacement at all.
    const DeterministicRun pristine = deterministic_run(xbe, "jsrf_diff_pristine", script + L" --replacements none");
    bool ok = check_run(pristine, kModeLine, true);
    CHECK(pristine.log_text.find("game: 0 functions replaced") != std::string::npos);
    std::string err;
    const std::optional<host::lockstep::HashLog> reference =
        host::lockstep::parse_hash_log(read_all(pristine.hashes), err);
    REQUIRE_MESSAGE(reference, pristine.hashes.string(), ": ", err);
    CHECK_MESSAGE(reference->frames.size() >= kCompareFrames, "the pristine run ends at frame ",
                  reference->frames.size());
    ok = ok && reference->frames.size() >= kCompareFrames;

    // The real replacements (the default set), compared frame by frame with the pristine run: no difference, past
    // frame 4000 (its own hash log counts the frames it compared).
    const DeterministicRun real =
        deterministic_run(xbe, "jsrf_diff_real", script + L" --hash-compare " + quote_path(pristine.hashes));
    ok = check_run(real, kModeLine, true) && ok;
    CHECK(real.log_text.find("game: 3 functions replaced: rng_seed, rng_next15, rng_next_unit") != std::string::npos);
    CHECK(real.log_text.find("lockstep: diverged") == std::string::npos);
    const std::optional<host::lockstep::HashLog> real_log = host::lockstep::parse_hash_log(read_all(real.hashes), err);
    REQUIRE_MESSAGE(real_log, real.hashes.string(), ": ", err);
    CHECK_MESSAGE(real_log->frames.size() >= kCompareFrames, "the real run ends at frame ", real_log->frames.size());
    ok = ok && real_log->frames.size() >= kCompareFrames;

    // Criterion 2: A/B of every call of the real RNG runs to its end, and compared the functions the run calls.
    // rng_next15 is never called in this run (spec criterion 5), so it shows 0.
    const DeterministicRun ab_real = deterministic_run(
        xbe, "jsrf_diff_ab_real", script + L" --ab rng_seed,rng_next15,rng_next_unit --ab-every 1",
        /*paced=*/false, /*hash_log=*/false, kAbVirtualSeconds);
    ok = check_run(ab_real, kModeLine, false) && ok;
    const long seeds = comparisons_of(ab_real.log_text, "rng_seed");
    const long units = comparisons_of(ab_real.log_text, "rng_next_unit");
    MESSAGE("A/B of the real RNG: rng_seed ", seeds, ", rng_next15 ", comparisons_of(ab_real.log_text, "rng_next15"),
            ", rng_next_unit ", units, " comparisons");
    CHECK(seeds > 0);
    CHECK(units > 0);
    ok = ok && seeds > 0 && units > 0;

    // A/B on the planted replacement in place of the real rng_next_unit: exit code 5 at its first compared call, which
    // is its first call (spec M9-D7), naming it.
    const fs::path planted = write_file("jsrf_diff_planted", "-rng_next_unit\nplanted_rng_next_unit\n");
    const DeterministicRun ab =
        deterministic_run(xbe, "jsrf_diff_ab",
                          script + L" --replacements " + quote_path(planted) + L" --ab planted_rng_next_unit",
                          /*paced=*/false, /*hash_log=*/false);
    ok = check_run(ab, kModeLine, false, /*expected_code=*/5, /*ends_by_run_for=*/false) && ok;
    const std::string ab_line = "A/B: planted_rng_next_unit differs from the original at call 1: ST0: original ";
    CHECK_MESSAGE(ab.log_text.find(ab_line) != std::string::npos, "no `", ab_line, "...` line");
    ok = ok && ab.log_text.find(ab_line) != std::string::npos;

    // The bisection over the real replacements and the planted one names the planted one.
    const fs::path suspects = write_file("jsrf_diff_suspects", "rng_seed\nrng_next15\nplanted_rng_next_unit\n");
    const fs::path bisect_log = unique_temp_path("jsrf_diff_bisect").replace_extension(".log");
    const auto [code, last] = bisect(xbe, pristine.hashes, suspects, bisect_log);
    CHECK(code == 0);
    CHECK(last == "culprit: planted_rng_next_unit");
    ok = ok && code == 0 && last == "culprit: planted_rng_next_unit";

    // A passing run leaves nothing behind; a failing one keeps its logs and names them.
    std::error_code ec;
    for (const DeterministicRun* r : {&pristine, &real, &ab_real, &ab}) {
        if (ok) {
            fs::remove(r->log, ec);
            fs::remove(r->hashes, ec);
        } else {
            MESSAGE("kept: ", r->log.string(), " and ", r->hashes.string());
        }
    }
    fs::remove(planted, ec);
    fs::remove(suspects, ec);
    if (ok) fs::remove(bisect_log, ec);
    else MESSAGE("kept: ", bisect_log.string(), " (the last bisection run's log)");
}
