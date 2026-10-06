// Spec M8 §1 criteria 1 and 2 (integration_save): a save written by one run loads in another, and the character select
// that follows the load draws its portrait through a render target. Run A plays save_game.txt from a warm snapshot,
// with saving unlocked by a poke of game variable 0x1B3 (spec M8-D2), and saves through the pause map; run B starts
// from run A's userdata and loads the save from the title's Load Game. Both are deterministic and unpaced. Needs
// JSRF_XBE.
#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <string>

#include "deterministic_run.h"
#include "integration_helpers.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

constexpr const char* kModeLine = "lockstep: deterministic mode, unpaced";
// Survey §3: the game writes its save at about frame 5460 (91 virtual seconds) and loads it by frame 2960 of run B;
// the character select follows by frame 3140. Each run gets about 9 virtual seconds more.
constexpr unsigned kSaveRunSeconds = 100;
constexpr unsigned kLoadRunSeconds = 85;
// Spec M8-D2: game variable 0x1B3 (the main-loop object at *(0x0022FCE0), variables from +0x7868, 4 bytes each) set
// to 0x80000001 at frame 4700, when the player stands in the garage: the map opens with SAVE offered.
constexpr const wchar_t* kUnlockSave = L"--poke *0x0022FCE0+0x7F34=0x80000001@4700";
// The save directory of the game's one save (survey §3), under the userdata's U: (title 5345000A).
constexpr const char* kSaveDir = "hdd/UDATA/5345000a/99271B32E8BB";
constexpr uintmax_t kSaveBytes = 41088;   // JSRFDATA.SAV, the game's fixed-size save

// The first log line at or after `from` (a log line index) that contains `text`, or lines.size().
size_t find_line(const std::vector<LogLine>& lines, size_t from, const std::string& text) {
    for (size_t i = from; i < lines.size(); ++i)
        if (lines[i].text.find(text) != std::string::npos) return i;
    return lines.size();
}

}  // namespace

TEST_CASE("save: a save written by one run loads in another (spec M8 criterion 1)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    // Run A: New Game, the garage, then the pause map's SAVE.
    RunOptions save_options;
    save_options.hash_log = false;
    save_options.run_for = kSaveRunSeconds;
    save_options.keep_userdata = true;
    const DeterministicRun a = deterministic_run(
        xbe, "jsrf_save_a", L"--input-script " + quote_path(script_path("save_game.txt")) + L" " + kUnlockSave,
        save_options);
    bool ok = check_run(a, kModeLine, true);
    CHECK(a.log_text.find("lockstep: poked") != std::string::npos);
    const fs::path save_dir = a.userdata / kSaveDir;
    std::error_code ec;
    CHECK_MESSAGE(fs::exists(save_dir / "SaveMeta.xbx", ec), "no SaveMeta.xbx in ", save_dir.string());
    const uintmax_t save_bytes = fs::file_size(save_dir / "JSRFDATA.SAV", ec);
    CHECK_MESSAGE(save_bytes == kSaveBytes, "JSRFDATA.SAV holds ", (ec ? 0 : save_bytes), " bytes");
    ok = ok && fs::exists(save_dir / "SaveMeta.xbx", ec) && save_bytes == kSaveBytes;

    // Run B: the title's Load Game, from run A's userdata.
    RunOptions load_options;
    load_options.hash_log = false;
    load_options.run_for = kLoadRunSeconds;
    load_options.userdata_from = a.userdata;
    const DeterministicRun b = deterministic_run(
        xbe, "jsrf_save_b", L"--input-script " + quote_path(script_path("load_game.txt")), load_options);
    ok = check_run(b, kModeLine, false) && ok;
    // After the load the game opens the mission file of a loaded game, which a New Game never opens (survey §3).
    const size_t loaded = find_line(b.lines, 0, "Media\\Mission\\mssn0197.bin");
    CHECK_MESSAGE(loaded < b.lines.size(), "run B never opened mssn0197.bin: the save did not load");
    ok = ok && loaded < b.lines.size();
    // Criterion 2: the character select renders its portrait into level 0 of a linear texture and samples it (spec
    // M8-D3). xd3d8 logs the target's creation; a `d3d: draws` line after it shows the frames that drew it were
    // counted. No draw in the run is skipped for any reason but `range`, no linear texture is bound as magenta, and no
    // fixed-function stage 2 or 3 samples a target unscaled.
    const size_t target = find_line(b.lines, 0, "d3d: color target ");
    CHECK_MESSAGE(target < b.lines.size(), "run B created no render target: the character select was not reached");
    const size_t counted = find_line(b.lines, target, "d3d: draws ");
    CHECK_MESSAGE(counted < b.lines.size(), "no `d3d: draws` line after the render target was created");
    ok = ok && target < b.lines.size() && counted < b.lines.size();
    CHECK(b.log_text.find("draw_target") == std::string::npos);
    ok = ok && b.log_text.find("draw_target") == std::string::npos;
    for (const LogLine& l : b.lines) {
        DrawStatsLine d;
        if (parse_draw_stats(l.text, d)) {
            CHECK_MESSAGE(d.skipped == d.range, "run B skipped draws for a reason other than \"range\": ", l.text);
            ok = ok && d.skipped == d.range;
        }
        CHECK_MESSAGE(l.text.find("TextureCache layout") == std::string::npos, "run B bound a texture as magenta: ", l.text);
        ok = ok && l.text.find("TextureCache layout") == std::string::npos;
    }

    for (const DeterministicRun* r : {&a, &b}) {
        if (ok) fs::remove(r->log, ec);
        else MESSAGE("kept: ", r->log.string());
    }
    if (ok) fs::remove_all(a.userdata, ec);
    else MESSAGE("kept: ", a.userdata.string(), " (run A's userdata, with the save)");
}
