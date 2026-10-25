// Spec M7 §1 criteria 2 and 5, M9 criterion 4 (integration_diff): the planted bad replacement, planted_rng_next_unit
// (multiplier 0x56), is caught twice. A/B mode stops the run that enables it with exit code 5, and
// tools/bisect_replacements.py, given a pristine run's hash log, names it among the real replacements. Every real
// replacement passes both checks: a run with all of them matches the pristine run's hash log past frame 4000, and an
// A/B run of all of them runs to its end with every one the script reaches compared. Every run is deterministic and
// unpaced, from its own copy of the warm snapshot (deterministic_run.h). The runs that compare hash logs scrub the
// guest stack below every row's call (--stack-scrub, spec M11-D8), the pristine reference included, so that the game's
// reads of stack it never wrote see the same zeros with and without the replacements. Needs JSRF_XBE.
#include <doctest/doctest.h>
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "deterministic_run.h"
#include "game/hybrid/replacements.h"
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
// The A/B run of the real replacements: 60 virtual seconds of new_game.txt, comparing each function's first call and
// every 64th after it (spec M9-D7). Comparing every call takes about 16 minutes on the release build (over 11 million
// comparisons of the matrix functions alone), which the ctest timeout does not allow.
constexpr unsigned kAbVirtualSeconds = 60;
constexpr const wchar_t* kAbEvery = L"64";

// The real replacements the A/B run never reaches: new_game.txt does not call them in 60 virtual seconds (found with
// the run's own options, 2026-10-06). They must show 0 comparisons, so the list stays true; their unit tests and the
// lockstep run check them, and save_game.txt and load_game.txt reach some (the areas' READMEs under game/src/).
const std::set<std::string> kNotReached = {
    "rng_next15",   // spec M7 criterion 5
    // Spec M22-R7: reached only from the chain's C++ (set_vertex_constants calls copy_transposed_transform, which calls
    // transpose_matrix; the owner wrappers call select_keyframe and blend_keyframes), which A/B compares as a whole.
    "render::transpose_matrix", "render::copy_transposed_transform", "render::select_keyframe",
    "render::blend_keyframes",
    "matrix::current_matrix", "matrix::reset_rotation", "matrix::set_translation", "matrix::translate_x",
    "matrix::scale", "matrix::scale_uniform", "matrix::scale_x", "matrix::scale_y", "matrix::scale_z",
    // look_at (0x001BAF70) is multiply_right's only caller; once it is replaced, multiply_right is reached only from
    // look_at's C++, which A/B compares as a whole.
    "matrix::multiply_right",
    // The math library (game/src/math/README.md). The three inside_* tests are reached only through
    // point_in_triangle's tail jump, which lands on their replacements on both sides of its A/B.
    "math::subtract_in_place", "math::horizontal_distance_squared", "math::rotate_y", "math::negate",
    "math::lerp_scalar", "math::lerp_color", "math::clamp_int", "math::clamp_uint", "math::scale_to_int",
    "math::hypotenuse", "math::make_ray", "math::inside_yz", "math::inside_zx", "math::inside_xy",
    "math::planes_facing",
    // The gamma ramp (0x00151DD0, plan M18 T6.4) was clamp_float's only caller in the garage; its C++ calls it
    // directly.
    "math::clamp_float",
    // 0x00186A90 (spec M19-D4): the render library's 0x00152E90, 0x001533D0 and 0x00153520 call it; new_game.txt,
    // fast_route213.txt and garage_free_roam.txt never do (every-call A/B, 2026-10-20: 0 comparisons).
    "math::reciprocal",
    // XAPILIB's heap (game/src/xapi/README.md). Only RtlReAllocateHeap (0x0014A12E) calls extra_stuff, and no script
    // reaches that. RtlSizeHeap's only caller (_msize) and the return of a range record's (the range and decommit
    // helpers) are replaced rows, whose C++ calls these directly: their A/B entries are never reached.
    "xapi::extra_stuff", "xapi::block_size", "xapi::return_uncommitted_range",
    // M12 (spec M12 §1 criterion 4; the rows no script reaches are in each area's README with their unit tests).
    // _atol and its isspace: no loader new_game.txt reaches parses numbers from text.
    "crt::atol", "crt::is_space",
    // The progress object (game/src/progress/README.md): most of its methods run in menus, saves and stages that
    // new_game.txt does not reach; save_game.txt and load_game.txt reach some of them.
    "progress::flag_matches", "progress::write_flag", "progress::flag_is_set", "progress::set_flag",
    "progress::clear_status_bit", "progress::open_spot", "progress::spot_is_open", "progress::mark_spot_done",
    "progress::spot_done_recently", "progress::spot_open_not_done", "progress::clear_recent_spots",
    "progress::copy_done_to_recent_spots", "progress::count_recent_spots", "progress::count_stage_spots",
    "progress::count_recent_stage_spots", "progress::spot_is_done", "progress::set_value_08", "progress::set_value_0c",
    "progress::get_counter_and_seconds", "progress::set_stage_bit", "progress::stage_slot", "progress::set_stage_slot",
    "progress::fill_stage_slot", "progress::set_options_ab", "progress::set_option_c", "progress::option_c",
    "progress::set_value_29f8", "progress::set_bit_29fc", "progress::set_bit_2a1c", "progress::bit_2a1c",
    "progress::count_bits_2a1c", "progress::set_bit_34cc", "progress::bit_34cc", "progress::increment_tally",
    "progress::tally", "progress::set_tally", "progress::spot_map", "progress::spot_map_value", "progress::get_record",
    "progress::submit_record", "progress::insert_default_records", "progress::load_save", "progress::write_save",
    "progress::reset_keeping_flag_set_3", "progress::reset_keeping_records", "progress::reset_keeping_options",
    "progress::back_up", "progress::restore_keeping_flag_set_3", "progress::restore_keeping_records",
    "progress::restore", "progress::set_status_bit",
    // The mark textures' handlers (type 24, game/src/media/README.md): loaded for a stage, not in the garage.
    "media::mark_begin", "media::mark_is_loaded", "media::mark_get",
    // The graffiti-spot registry's queries and the spot task (game/src/graffiti/README.md): a stage's spots, not the
    // garage's.
    "graffiti::first_spot", "graffiti::set_spot_active", "graffiti::spot_active", "graffiti::set_spot_position",
    "graffiti::count_spots", "graffiti::count_marked_spots", "graffiti::count_owned_spots",
    "graffiti::count_team_spots", "graffiti::all_spots_marked", "graffiti::track_current_object",
    "graffiti::save_marks", "graffiti::place_spot", "graffiti::place_spot_by_key", "graffiti::set_group_value",
    "graffiti::set_group_value_by_id",
    // The task tree's helpers (game/src/task/README.md): construct's and destroy's C++ call them directly, so their
    // own A/B entries are never reached; clear_chain's class does not run in the garage.
    "task::append_sibling", "task::attach", "task::schedule", "task::unschedule", "task::register_task",
    "task::unregister_task", "task::clear_chain",
    // The text printer, the checkpoints and the light (game/src/text/README.md): print_in_game's C++ calls the
    // printer's functions directly, and the checkpoints and the light belong to stages.
    "text::double_byte_kind", "text::find_double_byte", "text::find_kanji", "text::find_single_byte",
    "text::set_colour", "text::add_double_byte_glyph", "text::add_single_byte_glyph", "text::layout_glyph",
    "text::single_byte_width", "text::measure", "text::layout_glyph_in_game", "text::take_checkpoint",
    "text::take_checkpoint_in_game", "text::count_checkpoints_with_key_a", "text::count_checkpoints_with_key_b",
    "text::current_checkpoint_position", "text::checkpoint_cursor", "text::all_checkpoints_taken",
    "text::checkpoint_key_a", "text::update_light", "text::print_spots_left", "text::print_text", "text::print",
    "text::update_checkpoints", "text::animate_checkpoints", "text::destroy_light",
    // The volume transform (game/src/draw/README.md): the graffiti queries' only, not reached in the garage. The
    // colour packers' callers in the garage are 0x00150D90's C++ (plan M18 T6.3); their other callers (0x00152E90,
    // 0x00154560, 0x00155150) are not reached.
    "draw::transform_volume", "draw::pack_rgb", "draw::pack_argb",
    // Spec M20 wave 1. find_key_interval's caller in the garage, 0x000B45A0, is now objects::interpolate_track's C++,
    // and model::sort_depths' only caller, 0x00061F10, is model::sort_visible_particles' C++; A/B compares each caller
    // as a whole. The stage's key-frame channels, save slots and menu cursor, and the emitter's
    // game-chain setters, sprite triangles, billboards and wide frame step, are not reached by new_game.txt (their
    // areas' READMEs name the unit tests that cover them).
    "find_key_interval", "model::sort_depths",
    "stage::first_marked_set_count", "stage::set_channel_animation", "stage::channel_values", "stage::advance_channel",
    "stage::reset_header", "stage::fill_group", "stage::index_table_value", "stage::set_marks", "stage::record_address",
    "stage::header_field", "stage::group_field", "stage::load_save_slot", "stage::first_save_marker",
    "stage::select_previous", "stage::select_next", "stage::step_back", "stage::step_forward",
    "model::locate_pair", "model::set_game_chain_position", "model::set_game_chain_direction",
    "model::clear_game_chain", "model::write_sprite_triangles", "model::write_scaled_billboard",
    "model::write_axes_billboard", "model::advance_frame_wide",
};

// The count after `name` in the A/B summary line ("A/B: <n> comparisons (rng_seed 2, rng_next15 0, ...)"), or -1.
long comparisons_of(const std::string& log, const std::string& name) {
    const size_t line = log.find("A/B: ");
    if (line == std::string::npos) return -1;
    const size_t open = log.find('(', line);
    for (const std::string& before : {std::string("("), std::string(", ")}) {
        const size_t at = log.find(before + name + " ", open);
        if (at != std::string::npos) return std::strtol(log.c_str() + at + before.size() + name.size() + 1, nullptr, 10);
    }
    return -1;
}

// Every real (not planted) row of the table, in table order.
std::vector<std::string> real_replacements() {
    std::vector<std::string> names;
    for (const game::Replacement& r : game::replacements())
        if (!r.planted) names.push_back(r.name);
    return names;
}

// The real rows A/B can compare: all but the lockstep-only ones (spec M11-D3), which the hash compare checks instead.
std::vector<std::string> ab_replacements() {
    std::vector<std::string> names;
    for (const game::Replacement& r : game::replacements())
        if (!r.planted && !r.lockstep_only_reason) names.push_back(r.name);
    return names;
}

// The options of a run with --stack-scrub: hash-logged, `run_for` virtual seconds, with the scrubbed runs' time limit.
RunOptions scrubbed_options(unsigned run_for = kRunForVirtualSeconds) {
    RunOptions o;
    o.run_for = run_for;
    o.timeout_s = kScrubbedBootSeconds;
    return o;
}

std::string joined(const std::vector<std::string>& names, const char* separator) {
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : separator) + n;
    return out;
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
                              L" --hidden-window --mute --deterministic --unpaced --stack-scrub --run-for " +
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
          "pristine run and pass A/B (spec M7 criterion 5, M9 criterion 4)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const std::wstring script = L"--input-script " + quote_path(script_path("new_game.txt"));
    const std::wstring scrubbed = script + L" --stack-scrub";

    // The pristine reference: no replacement at all, every row's original run through its entry with the scrub.
    const DeterministicRun pristine =
        deterministic_run(xbe, "jsrf_diff_pristine", scrubbed + L" --replacements none", scrubbed_options());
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
    const DeterministicRun real = deterministic_run(
        xbe, "jsrf_diff_real", scrubbed + L" --hash-compare " + quote_path(pristine.hashes), scrubbed_options());
    ok = check_run(real, kModeLine, true) && ok;
    const std::vector<std::string> names = real_replacements();
    const std::string replaced_line =
        "game: " + std::to_string(names.size()) + " functions replaced: " + joined(names, ", ");
    CHECK_MESSAGE(real.log_text.find(replaced_line) != std::string::npos, "no `", replaced_line, "` line");
    CHECK(real.log_text.find("lockstep: diverged") == std::string::npos);
    const std::optional<host::lockstep::HashLog> real_log = host::lockstep::parse_hash_log(read_all(real.hashes), err);
    REQUIRE_MESSAGE(real_log, real.hashes.string(), ": ", err);
    CHECK_MESSAGE(real_log->frames.size() >= kCompareFrames, "the real run ends at frame ", real_log->frames.size());
    ok = ok && real_log->frames.size() >= kCompareFrames;

    // M7 criterion 2 and M9 criterion 4: A/B of every real replacement runs to its end, and compared each one the
    // script reaches at least once; the ones it never reaches show 0. It is also hash-compared with the pristine run:
    // A/B restores what the original wrote before the replacement runs, so a footprint that missed a write (applied
    // twice, never compared) would change the game's state and diverge (spec M9-D7).
    // Lockstep-only rows (spec M11-D3) are left out: --ab refuses them, and the hash compare above checks them.
    const std::vector<std::string> ab_names_list = ab_replacements();
    std::vector<std::string> lockstep_names;
    for (const std::string& name : names) {
        if (std::find(ab_names_list.begin(), ab_names_list.end(), name) == ab_names_list.end())
            lockstep_names.push_back(name);
    }
    if (!lockstep_names.empty())
        MESSAGE(lockstep_names.size(), " lockstep-only rows are checked by the hash compare, not A/B: ",
                joined(lockstep_names, ", "));
    const std::string ab_list = joined(ab_names_list, ",");   // the names are ASCII
    const std::wstring ab_names(ab_list.begin(), ab_list.end());
    const DeterministicRun ab_real = deterministic_run(
        xbe, "jsrf_diff_ab_real",
        scrubbed + L" --ab " + ab_names + L" --ab-every " + kAbEvery + L" --hash-compare " + quote_path(pristine.hashes),
        scrubbed_options(kAbVirtualSeconds));
    ok = check_run(ab_real, kModeLine, false) && ok;
    CHECK(ab_real.log_text.find("lockstep: diverged") == std::string::npos);
    ok = ok && ab_real.log_text.find("lockstep: diverged") == std::string::npos;
    for (const std::string& name : ab_names_list) {
        const long count = comparisons_of(ab_real.log_text, name);
        const bool reached = kNotReached.count(name) == 0;
        CHECK_MESSAGE((reached ? count > 0 : count == 0), name, ": ", count, " comparisons, expected ",
                      std::string(reached ? "some" : "none (kNotReached)"));
        ok = ok && (reached ? count > 0 : count == 0);
    }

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
