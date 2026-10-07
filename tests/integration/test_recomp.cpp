// Spec M13 §2.1 criterion 3 (integration_recomp): the recompiled code on the hybrid host. A run with every function's
// translation on (--recompiled all, the decompiled rows on too) matches a pristine run's hash log frame for frame, and an
// A/B run of the recompiled rows (each one's first call and every 64th) finds no difference and still matches it. Both
// scrub the guest stack as the pristine run does (spec M11-D8). Needs JSRF_XBE and a jsrf.exe built with it, which
// carries the translation (spec M13-D1); a jsrf.exe without one skips the test.
#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>

#include "deterministic_run.h"
#include "integration_helpers.h"
#include "lockstep/hash_log.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

constexpr const char* kModeLine = "lockstep: deterministic mode, unpaced";
// The recompiled run must match the pristine one to this frame at least (120 virtual seconds is about 7,190 frames).
constexpr size_t kCompareFrames = 4000;
// The A/B run: 60 virtual seconds, comparing each recompiled row's first call and every 64th.
constexpr unsigned kAbVirtualSeconds = 60;
constexpr const wchar_t* kAbEvery = L"64";

RunOptions scrubbed_options(unsigned run_for = kRunForVirtualSeconds) {
    RunOptions o;
    o.run_for = run_for;
    o.timeout_s = kScrubbedBootSeconds;
    return o;
}

// The number of comparisons in "A/B recompiled: <n> comparisons of ...", or -1.
long long recompiled_comparisons(const std::string& log) {
    const std::string key = "A/B recompiled: ";
    const size_t at = log.find(key);
    return at == std::string::npos ? -1 : std::strtoll(log.c_str() + at + key.size(), nullptr, 10);
}

}  // namespace

TEST_CASE("recomp: every function recompiled matches a pristine run, and A/B of the recompiled rows finds no "
          "difference (spec M13 criterion 3)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const std::wstring scrubbed = L"--input-script " + quote_path(script_path("new_game.txt")) + L" --stack-scrub";

    const DeterministicRun pristine =
        deterministic_run(xbe, "jsrf_recomp_pristine", scrubbed + L" --replacements none", scrubbed_options());
    bool ok = check_run(pristine, kModeLine, true);
    std::string err;
    const std::optional<host::lockstep::HashLog> reference =
        host::lockstep::parse_hash_log(read_all(pristine.hashes), err);
    REQUIRE_MESSAGE(reference, pristine.hashes.string(), ": ", err);

    const DeterministicRun recompiled =
        deterministic_run(xbe, "jsrf_recomp_all",
                          scrubbed + L" --recompiled all --hash-compare " + quote_path(pristine.hashes),
                          scrubbed_options());
    if (recompiled.log_text.find("has no translation of the game") != std::string::npos) {
        MESSAGE("this jsrf.exe was built without the translation (build it with -Xbe); skipping");
        return;
    }
    ok = check_run(recompiled, kModeLine, true) && ok;
    CHECK(recompiled.log_text.find("recomp: ") != std::string::npos);
    CHECK(recompiled.log_text.find("lockstep: diverged") == std::string::npos);
    const std::optional<host::lockstep::HashLog> recompiled_log =
        host::lockstep::parse_hash_log(read_all(recompiled.hashes), err);
    REQUIRE_MESSAGE(recompiled_log, recompiled.hashes.string(), ": ", err);
    CHECK_MESSAGE(recompiled_log->frames.size() >= kCompareFrames, "the recompiled run ends at frame ",
                  recompiled_log->frames.size());
    ok = ok && recompiled_log->frames.size() >= kCompareFrames;

    // A/B leaves the original's results, which equal the translation's, so the run still matches the pristine one.
    const DeterministicRun ab = deterministic_run(
        xbe, "jsrf_recomp_ab",
        scrubbed + L" --recompiled all --ab recompiled --ab-every " + kAbEvery + L" --hash-compare " +
            quote_path(pristine.hashes),
        scrubbed_options(kAbVirtualSeconds));
    ok = check_run(ab, kModeLine, false) && ok;
    CHECK(ab.log_text.find("lockstep: diverged") == std::string::npos);
    const long long comparisons = recompiled_comparisons(ab.log_text);
    CHECK_MESSAGE(comparisons > 100000, "A/B recompiled: ", comparisons, " comparisons");
    ok = ok && comparisons > 100000 && ab.log_text.find("lockstep: diverged") == std::string::npos;

    std::error_code ec;
    if (ok) {
        for (const DeterministicRun* r : {&pristine, &recompiled, &ab}) {
            fs::remove(r->log, ec);
            fs::remove(r->hashes, ec);
        }
    }
}
