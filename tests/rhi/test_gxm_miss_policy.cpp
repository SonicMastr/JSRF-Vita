#include <doctest/doctest.h>
#include "gxm/m17/bank_format.h"
#include "gxm/m17/miss_policy.h"
#include "gxm/m17/statistics.h"
#include <cstring>
#include <string>
#include <vector>

// M17-D11 (what a bank miss does) and M17-D22 (the statistic lines), plan Task 15.
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {

BuildIdentity test_identity() {
    BuildIdentity id;
    for (size_t i = 0; i < id.emitter_sha256.size(); ++i) id.emitter_sha256[i] = uint8_t(0x30 + i);
    id.format = 1;
    return id;
}

// A GXP the bank accepts: the 0x40-byte header with its size field (bank_format.h kGxpHeaderBytes), then the tag.
std::vector<uint8_t> gxp(uint8_t tag) {
    std::vector<uint8_t> bytes(kGxpHeaderBytes, tag);
    const uint32_t size = kGxpHeaderBytes;
    std::memcpy(bytes.data() + kGxpSizeFieldOffset, &size, sizeof size);
    return bytes;
}

VertexProgramKey nv2a_key(uint32_t tag, Lowering lowering) {
    VertexProgramKey key;
    key.family = Family::Nv2aVertex;
    key.xvs = {0x2078u | (1u << 16), tag, 2, 3};
    key.lowering = lowering;
    return key;
}

FragmentProgramKey combiner_key(uint32_t tag) {
    FragmentProgramKey key;
    key.family = Family::Combiner;
    key.combiner.words[0] = tag;
    return key;
}

// A draw naming a bounded vertex program (tag 1), its strict twin (tag 1, strict) and a combiner (tag 7).
DrawKeys bounded_draw() {
    DrawKeys keys;
    keys.vertex = nv2a_key(1, Lowering::Bounded);
    keys.strict_fallback = nv2a_key(1, Lowering::Strict);
    keys.fragment = combiner_key(7);
    return keys;
}

DrawKeys strict_draw() {
    DrawKeys keys;
    keys.vertex = nv2a_key(2, Lowering::Strict);
    keys.fragment = combiner_key(7);
    return keys;
}

// Which programs the test bank holds.
struct Contents {
    bool bounded = false, strict = false, strict_two = false, fragment = false;
};

// The bank file's bytes and the view onto them; keep both alive together.
struct TestBank {
    std::vector<uint8_t> bytes;
    BankView view;
    TestBank(std::vector<uint8_t> file, BankView v) : bytes(std::move(file)), view(v) {}
};

TestBank make_bank(const Contents& contents) {
    BankWriter writer(test_identity());
    size_t index = 0;
    for (const SyntheticProgram program :
         {SyntheticProgram::PresentVertex, SyntheticProgram::PresentFragment, SyntheticProgram::ClearVertex,
          SyntheticProgram::ClearFragment, SyntheticProgram::MagentaFragment}) {
        writer.set_synthetic(program, gxp(uint8_t(0xE0 + index++)));
    }
    if (contents.bounded) writer.add(nv2a_key(1, Lowering::Bounded), gxp(0x11));
    if (contents.strict) writer.add(nv2a_key(1, Lowering::Strict), gxp(0x12));
    if (contents.strict_two) writer.add(nv2a_key(2, Lowering::Strict), gxp(0x13));
    if (contents.fragment) writer.add(combiner_key(7), gxp(0x21));
    std::vector<uint8_t> file = writer.finish();
    std::string why;
    // The vector's buffer does not move when the TestBank is moved, so the view stays valid.
    auto opened = BankView::open({file.data(), file.size()}, test_identity(), why);
    REQUIRE_MESSAGE(opened.has_value(), why);
    BankView view = *opened;
    return TestBank(std::move(file), view);
}

}  // namespace

TEST_CASE("miss policy: both programs present is exact and logs nothing") {
    TestBank bank = make_bank({true, true, true, true});
    MissLog log;
    CHECK(resolve(bounded_draw(), bank.view, false, log) == Resolution::Exact);
    CHECK(resolve(strict_draw(), bank.view, false, log) == Resolution::Exact);
    CHECK(resolve(bounded_draw(), bank.view, true, log) == Resolution::Exact);
    CHECK(log.pending().empty());
}

TEST_CASE("miss policy: a bounded miss with the strict program present falls back to strict") {
    TestBank bank = make_bank({false, true, false, true});
    MissLog log;
    const Resolved resolved = resolve_draw(bounded_draw(), bank.view, false, log);
    CHECK(resolved.resolution == Resolution::StrictFallback);
    CHECK(resolved.strict_vertex);
    // Only the bounded key is missing, so only it is logged.
    REQUIRE(log.pending().size() == 1);
    CHECK(log.pending()[0] == key_text(nv2a_key(1, Lowering::Bounded)));
}

TEST_CASE("miss policy: a bounded miss with no strict program in the bank fails and logs both keys") {
    TestBank bank = make_bank({false, false, false, true});
    MissLog log;
    CHECK(resolve(bounded_draw(), bank.view, false, log) == Resolution::Fail);
    REQUIRE(log.pending().size() == 2);
    CHECK(log.pending()[0] == key_text(nv2a_key(1, Lowering::Bounded)));
    CHECK(log.pending()[1] == key_text(nv2a_key(1, Lowering::Strict)));
}

TEST_CASE("miss policy: a bounded miss without a recorded strict fallback fails") {
    TestBank bank = make_bank({false, true, false, true});
    DrawKeys keys = bounded_draw();
    keys.strict_fallback.reset();
    MissLog log;
    CHECK(resolve(keys, bank.view, false, log) == Resolution::Fail);
}

TEST_CASE("miss policy: a fragment miss draws magenta") {
    TestBank bank = make_bank({true, true, true, false});
    MissLog log;
    const Resolved resolved = resolve_draw(bounded_draw(), bank.view, false, log);
    CHECK(resolved.resolution == Resolution::Magenta);
    CHECK_FALSE(resolved.strict_vertex);
    REQUIRE(log.pending().size() == 1);
    CHECK(log.pending()[0] == key_text(combiner_key(7)));
}

TEST_CASE("miss policy: a stage-family fragment miss draws magenta too") {
    TestBank bank = make_bank({true, true, true, true});
    DrawKeys keys = strict_draw();
    keys.fragment.family = Family::Stage;
    keys.fragment.combiner = {};
    MissLog log;
    CHECK(resolve(keys, bank.view, false, log) == Resolution::Magenta);
}

TEST_CASE("miss policy: a bounded vertex miss and a fragment miss draw magenta on the strict program") {
    TestBank bank = make_bank({false, true, false, false});
    MissLog log;
    const Resolved resolved = resolve_draw(bounded_draw(), bank.view, false, log);
    CHECK(resolved.resolution == Resolution::Magenta);
    CHECK(resolved.strict_vertex);
    CHECK(log.pending().size() == 2);
}

TEST_CASE("miss policy: a vertex miss fails") {
    TestBank bank = make_bank({true, true, false, true});
    MissLog log;
    CHECK(resolve(strict_draw(), bank.view, false, log) == Resolution::Fail);
    REQUIRE(log.pending().size() == 1);
    CHECK(log.pending()[0] == key_text(nv2a_key(2, Lowering::Strict)));
}

TEST_CASE("miss policy: a fixed-function vertex miss fails") {
    TestBank bank = make_bank({true, true, true, true});
    DrawKeys keys = strict_draw();
    keys.vertex = VertexProgramKey{};
    keys.vertex.family = Family::FixedVertex;
    MissLog log;
    CHECK(resolve(keys, bank.view, false, log) == Resolution::Fail);
}

TEST_CASE("miss policy: any miss under strict or deterministic fails, and is still logged") {
    {
        TestBank bank = make_bank({false, true, true, true});
        MissLog log;
        CHECK(resolve(bounded_draw(), bank.view, true, log) == Resolution::Fail);
        CHECK(log.pending().size() == 1);
    }
    {
        TestBank bank = make_bank({true, true, true, false});
        MissLog log;
        CHECK(resolve(bounded_draw(), bank.view, true, log) == Resolution::Fail);
        CHECK(log.pending().size() == 1);
    }
}

TEST_CASE("miss policy: each missed key is logged once per run") {
    TestBank bank = make_bank({false, true, true, false});
    MissLog log;
    for (int i = 0; i < 5; ++i) resolve(bounded_draw(), bank.view, false, log);
    CHECK(log.pending().size() == 2);        // the bounded vertex key and the combiner key
    resolve(strict_draw(), bank.view, false, log);
    CHECK(log.pending().size() == 2);        // the combiner key is known already
    // Forgetting what was written out does not make the keys new again.
    log.clear_pending();
    resolve(bounded_draw(), bank.view, false, log);
    CHECK(log.pending().empty());
    CHECK(log.known_count() == 2);
}

TEST_CASE("miss policy: key text is the lower-case hex of the canonical encoding") {
    const VertexProgramKey vertex = nv2a_key(1, Lowering::Bounded);
    const std::vector<uint8_t> bytes = encode_key(vertex);
    std::string expected = "vertex ";
    for (const uint8_t byte : bytes) {
        expected += "0123456789abcdef"[byte >> 4];
        expected += "0123456789abcdef"[byte & 15];
    }
    CHECK(key_text(vertex) == expected);
    CHECK(key_text(nv2a_key(1, Lowering::Strict)) != key_text(vertex));
    CHECK(key_text(combiner_key(7)).rfind("fragment ", 0) == 0);
    CHECK(key_text(combiner_key(7)) != key_text(combiner_key(8)));
}

TEST_CASE("miss policy: MissLog dedupes by text") {
    MissLog log;
    CHECK(log.append("vertex 00"));
    CHECK_FALSE(log.append("vertex 00"));
    CHECK(log.append("fragment 00"));
    REQUIRE(log.pending().size() == 2);
    CHECK(log.pending()[0] == "vertex 00");
}

TEST_CASE("miss policy: count_resolution counts misses by kind") {
    BackendStats stats;
    count_resolution(stats, Resolution::Exact);
    count_resolution(stats, Resolution::StrictFallback);
    count_resolution(stats, Resolution::StrictFallback);
    count_resolution(stats, Resolution::Magenta);
    count_resolution(stats, Resolution::Fail);
    CHECK(stats.bank_misses == 4);
    CHECK(stats.strict_fallbacks == 2);
    CHECK(stats.magenta_draws == 1);
}

TEST_CASE("backend statistics: lines equal the M17-D22 strings exactly") {
    BackendStats stats;
    stats.bank_misses = 7;
    stats.strict_fallbacks = 3;
    stats.magenta_draws = 4;
    stats.slot_overflows = 1;
    stats.split_draws = 2;
    stats.slot_peak_bytes = 1048576;
    stats.scenes_per_frame_overflows = 5;
    stats.patcher_failures = 0;
    stats.vertex_programs_patched = 12;
    stats.fragment_programs_patched = 34;
    stats.uniforms_reused = 900;
    stats.uniforms_total = 1000;
    stats.opaque_alpha_draws = 321;
    stats.fragment_free_draws = 44;
    stats.alpha_certified_draws = 36;
    stats.culled_draws = 40;
    stats.arena_runs_in_place = 11;
    stats.arena_runs_copied = 22;
    stats.resident_runs = 33;
    const std::vector<std::string> lines = stats.statistic_lines();
    REQUIRE(lines.size() == 9);
    CHECK(lines[0] == "GXM bank: misses 7 (strict fallback 3, magenta 4)");
    CHECK(lines[1] == "GXM slots: overflows 1, split draws 2, peak bytes 1048576");
    CHECK(lines[2] == "GXM targets: scenes-per-frame overflows 5");
    CHECK(lines[3] == "GXM patcher: failures 0, vertex programs 12, fragment programs 34");
    CHECK(lines[4] == "GXM uniforms: reused 900 of 1000");
    CHECK(lines[5] == "GXM opaque alpha: 321 draws without fragment discard");
    // Spec M18-D4.14, D4.15: the draws that ran without a fragment program, and the alpha-certified ones among them.
    CHECK(lines[6] == "GXM fragment-free draws: 44 without a fragment program, 36 of them alpha-certified");
    // Spec M18-D4.19: the fixed-function draws wholly beyond a side of the screen.
    CHECK(lines[7] == "GXM culled draws: 40 wholly beyond a side of the screen");
    // Spec M17-D5a: the vertex and index runs drawn where the frame arenas hold them, and those copied into the slots.
    // Spec M18-D4.11: and the resident vertex runs drawn where they lie in the guest block.
    CHECK(lines[8] == "GXM frame arenas: runs drawn in place 11, runs copied 22, resident runs 33");
}

TEST_CASE("backend statistics: a fresh run reports zeros") {
    const std::vector<std::string> lines = BackendStats{}.statistic_lines();
    REQUIRE(lines.size() == 9);
    CHECK(lines[0] == "GXM bank: misses 0 (strict fallback 0, magenta 0)");
    CHECK(lines[1] == "GXM slots: overflows 0, split draws 0, peak bytes 0");
    CHECK(lines[2] == "GXM targets: scenes-per-frame overflows 0");
    CHECK(lines[3] == "GXM patcher: failures 0, vertex programs 0, fragment programs 0");
    CHECK(lines[4] == "GXM uniforms: reused 0 of 0");
    CHECK(lines[5] == "GXM opaque alpha: 0 draws without fragment discard");
    CHECK(lines[6] == "GXM fragment-free draws: 0 without a fragment program, 0 of them alpha-certified");
    CHECK(lines[7] == "GXM culled draws: 0 wholly beyond a side of the screen");
    CHECK(lines[8] == "GXM frame arenas: runs drawn in place 0, runs copied 0, resident runs 0");
}

TEST_CASE("backend statistics: the time scopes summed over frame windows, one line per window and scope") {
    ScopeWindows windows({{2, 3}, {3, 5}, {9, 9}}, {"execute", "keys and plans"});
    CHECK_FALSE(windows.empty());
    CHECK(ScopeWindows{}.empty());
    // Frames 1-5: frame n spends 10 n us executing and n us on keys. Frame 3 belongs to both of the first two windows.
    for (uint64_t frame = 1; frame <= 5; ++frame) {
        const uint64_t us[2] = {10 * frame, frame};
        windows.add_frame(frame, us);
    }
    const std::vector<std::string> lines = windows.lines();
    REQUIRE(lines.size() == 6);
    CHECK(lines[0] == "GXM time window 2-3 execute: 50 us over 2 frames");
    CHECK(lines[1] == "GXM time window 2-3 keys and plans: 5 us over 2 frames");
    CHECK(lines[2] == "GXM time window 3-5 execute: 120 us over 3 frames");
    CHECK(lines[3] == "GXM time window 3-5 keys and plans: 12 us over 3 frames");
    CHECK(lines[4] == "GXM time window 9-9 execute: 0 us over 0 frames");   // never reached
    CHECK(lines[5] == "GXM time window 9-9 keys and plans: 0 us over 0 frames");
}

TEST_CASE("backend statistics: time scopes follow the nine lines") {
    BackendStats stats;
    stats.time_scopes.push_back({"execute", 1500, 3});
    const std::vector<std::string> lines = stats.statistic_lines();
    REQUIRE(lines.size() == 10);
    CHECK(lines[9] == "GXM time execute: 1500 us over 3");
}
