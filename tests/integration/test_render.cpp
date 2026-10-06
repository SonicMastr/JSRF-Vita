// Spec M5 §1 criterion 5 (integration_render): golden frames. One deterministic unpaced run of
// tests/integration/inputs/new_game.txt from a warm snapshot (deterministic_run.h) probes the frames listed in
// tests/golden/render_hashes.txt: the title over the attract demo's city and the GG's Garage. Each probe's dHash
// (spec M5-D6) must lie within a Hamming distance of 6 of its golden value, and no draw may be skipped for a reason
// other than "range". The frame queue never drops a probed frame (spec M5-D8), so each probe is exactly the frame
// asked for. Needs JSRF_XBE.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "deterministic_run.h"
#include "integration_helpers.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

// Spec M5-D6: the largest Hamming distance between a probe's dHash and its golden value that still passes.
constexpr int kMaxHammingDistance = 6;
// Virtual seconds of the run. A 90 s run of this script presented about 4,800 frames (2026-10-05 exploration, debug
// build), well past the last golden frame (3300).
constexpr unsigned kRenderRunForVirtualSeconds = 90;

// One line of tests/golden/render_hashes.txt: "<frame> <dHash, 16 hex digits> <what the frame shows>".
struct GoldenFrame {
    uint64_t frame = 0;
    uint64_t dhash = 0;
    std::string label;
};

// The golden frames, in file order. Blank lines and lines starting with '#' are skipped.
std::vector<GoldenFrame> read_golden(const fs::path& file) {
    std::vector<GoldenFrame> golden;
    std::istringstream in(read_all(file));
    for (std::string line; std::getline(in, line);) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        GoldenFrame g;
        unsigned long long frame = 0, dhash = 0;
        int label_at = 0;
        REQUIRE_MESSAGE(sscanf_s(line.c_str(), "%llu %llx %n", &frame, &dhash, &label_at) == 2,
                        file.string(), ": cannot read `", line, "`");
        g.frame = frame;
        g.dhash = dhash;
        g.label = line.substr(size_t(label_at));
        golden.push_back(g);
    }
    return golden;
}

}  // namespace

TEST_CASE("render: the title's city and the GG's Garage match their golden dHashes (spec M5 criterion 5)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden_file = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "render_hashes.txt";
    const std::vector<GoldenFrame> golden = read_golden(golden_file);
    REQUIRE_MESSAGE(!golden.empty(), golden_file.string(), " is missing or empty");
    std::wstring probe_list;   // "2300,3000,..."
    for (const GoldenFrame& g : golden) probe_list += (probe_list.empty() ? L"" : L",") + std::to_wstring(g.frame);

    const DeterministicRun r =
        deterministic_run(xbe, "jsrf_render", L"--input-script " + quote_path(script_path("new_game.txt")) +
                                                  L" --probe-frames " + probe_list,
                          false, false, kRenderRunForVirtualSeconds);
    bool run_ok = check_run(r, "lockstep: deterministic mode, unpaced", true);
    INFO("log: ", r.log.string());

    std::vector<ProbeLine> probes;
    for (const LogLine& l : r.lines) {
        ProbeLine p;
        if (parse_probe(l.text, p)) probes.push_back(p);
    }
    for (const GoldenFrame& g : golden) {
        const ProbeLine* found = nullptr;
        for (const ProbeLine& p : probes)
            if (p.frame == g.frame) found = &p;
        CHECK_RUN(found != nullptr, "no `probe frame` line for frame ", g.frame, " (", g.label, ")");
        if (!found) continue;
        const int distance = hamming_distance(found->dhash, g.dhash);
        // The line names the measured hash, so a deliberate re-baseline (risk M5-R2) can copy it.
        char measured[17];
        std::snprintf(measured, sizeof measured, "%016llx", static_cast<unsigned long long>(found->dhash));
        MESSAGE("frame ", g.frame, " (", g.label, "): dhash ", std::string(measured), ", distance ", distance);
        CHECK_RUN(distance <= kMaxHammingDistance, "frame ", g.frame, " (", g.label, ") is ", distance,
                  " bits from its golden dHash, more than ", kMaxHammingDistance, ": ", found->text);
    }

    int draw_lines = 0;
    for (const LogLine& l : r.lines) {
        DrawStatsLine d;
        if (!parse_draw_stats(l.text, d)) continue;
        ++draw_lines;
        CHECK_RUN(d.skipped == d.range, "draws skipped for a reason other than \"range\": ", l.text);
    }
    CHECK_RUN(draw_lines > 0, "no `d3d: draws` line");

    if (run_ok) {
        std::error_code ec;
        fs::remove(r.log, ec);
    }
}
