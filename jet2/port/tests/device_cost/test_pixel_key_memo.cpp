// The pixel shader found by a digest of the words it is made from (pixel_key_memo.h).
#include "doctest.h"

#include <stdint.h>
#include <string.h>

#include <vector>

#include "pixel_key_memo.h"

using jet2::device::PixelDigest;
using jet2::device::PixelKeyWords;
namespace word = jet2::device::word;

namespace {

struct State {
    uint32_t render[146] = {};
    uint32_t stages[4 * 32] = {};
    uint32_t inputs[6] = { 1, 2, 0, 0, 0, 0 };
};

State state_of(unsigned n) {
    State s;
    for (unsigned i = 0; i < 146; i++) s.render[i] = i * 7 + n;
    for (unsigned i = 0; i < 128; i++) s.stages[i] = i * 11 + n;
    return s;
}

// The port's digest of s, made by a digester that has read no state before, so it reads every window.
PixelDigest digest_of(const State & s) {
    return jet2::device::PixelKeyDigester().of(s.render, s.stages, s.inputs, 0);
}

// The same digest the plain way: every window's share in one sum, in the order of pixel_windows.h (the two input
// windows, the render windows, each stage's windows). What the digester keeps window by window.
PixelDigest full_digest(const State & s) {
    using namespace jet2::device::pixel_digest;
    const uint32_t tail[4] = { s.inputs[4], s.inputs[5], 0, 0 };
    Sums sums = { 0, 0 };
    unsigned window_number = 0;
    const auto add = [&](Lanes value) { sums += product_of(value, window_number++); };
    add(load(s.inputs));
    add(load(tail));
    for (const Window & window : kRenderWindows)
        add(load(s.render + window.first) & load(window.used));
    for (unsigned stage = 0; stage < 4; stage++)
        for (const Window & window : kStageWindows)
            add(load(s.stages + stage * 32 + window.first) & load(window.used));
    PixelDigest digest;
    memcpy(digest.lane, &sums, sizeof digest.lane);
    return digest;
}

}  // namespace

TEST_CASE("the digest of a state is the same for the same words, and another for a change of any word of the key") {
    const State s = state_of(3);
    const PixelDigest digest = digest_of(s);
    CHECK(digest_of(s) == digest);
    CHECK(full_digest(s) == digest);
    for (const PixelKeyWords::Range & range : PixelKeyWords::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++)
            for (uint32_t flip : { 1u, 0x80000000u }) {
                State changed = s;
                changed.render[at] ^= flip;
                CHECK_MESSAGE(!(digest_of(changed) == digest), at);
            }
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned at = PixelKeyWords::kStage.first; at < PixelKeyWords::kStage.first + PixelKeyWords::kStage.count; at++) {
            State changed = s;
            changed.stages[stage * 32 + at] += 1;
            CHECK_MESSAGE(!(digest_of(changed) == digest), (stage << 8 | at));
        }
    for (unsigned input = 0; input < 6; input++) {
        State changed = s;
        changed.inputs[input] ^= 1;
        CHECK_MESSAGE(!(digest_of(changed) == digest), input);
    }
}

TEST_CASE("the digest reads no word that is not of the key") {
    const State s = state_of(4);
    const PixelDigest digest = digest_of(s);
    State changed = s;
    for (unsigned at = 0; at < 146; at++) {
        bool listed = false;
        for (const PixelKeyWords::Range & range : PixelKeyWords::kRender)
            listed = listed || (at >= range.first && at < unsigned(range.first) + range.count);
        if (!listed) changed.render[at] += 12345;
    }
    for (unsigned at = 0; at < 128; at++)
        if (at % 32 < PixelKeyWords::kStage.first || at % 32 >= PixelKeyWords::kStage.first + PixelKeyWords::kStage.count)
            changed.stages[at] += 999;
    CHECK(digest_of(changed) == digest);
}

TEST_CASE("the states put by their digests are found by them, and alternating ones both stay") {
    static jet2::device::PixelDigestMemo memo;
    const State a = state_of(5);
    State b = a;
    b.render[word::kAlphaTestEnable] ^= 1;
    const PixelDigest da = digest_of(a), db = digest_of(b);
    CHECK(memo.find(da) == nullptr);
    static int shader_a, shader_b;   // the memo above keeps their addresses
    memo.put(da, &shader_a);
    memo.put(db, &shader_b);
    for (int i = 0; i < 3; i++) {
        CHECK(memo.find(da) == &shader_a);
        CHECK(memo.find(db) == &shader_b);
    }
}

TEST_CASE("a set of the memo holds two digests, both lanes compared, and a third evicts one") {
    static jet2::device::PixelDigestMemo memo;
    // one set: the set is chosen by the high half of lane 0 and the low bits of lane 1
    const PixelDigest a = { { 0, 1 } }, b = { { 1, 1 } }, c = { { 0, 33 } };
    static int shader_a, shader_b, shader_c;
    memo.put(a, &shader_a);
    CHECK(memo.find(b) == nullptr);   // b differs in lane 0 alone
    CHECK(memo.find(c) == nullptr);   // c in lane 1 alone
    memo.put(b, &shader_b);
    CHECK(memo.find(a) == &shader_a);
    CHECK(memo.find(b) == &shader_b);
    memo.put(c, &shader_c);
    CHECK(memo.find(c) == &shader_c);
    CHECK((memo.find(a) == &shader_a) + (memo.find(b) == &shader_b) == 1);
}

TEST_CASE("the digest made window by window is the full one, whatever was written and however often it is asked") {
    jet2::device::PreparedParts parts;
    jet2::device::PixelKeyDigester digester;
    State s = state_of(5);
    uint32_t seed = 12345;
    const auto roll = [&seed](uint32_t n) {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) % n;
    };
    for (int step = 0; step < 20000; step++) {
        const int writes = int(roll(4));   // none, or a few runs between two digests
        for (int write = 0; write < writes; write++) {
            const uint32_t first = roll(274), most = roll(8) == 0 ? 40u : 3u;
            uint32_t count = 1 + roll(most);
            if (first + count > 274) count = 274 - first;
            for (uint32_t i = first; i < first + count; i++)
                (i < 146 ? s.render[i] : s.stages[i - 146]) = roll(5);
            parts.words_changed(first, count);
        }
        if (roll(9) == 0) s.inputs[roll(6)] = roll(3);
        if (roll(5) == 0) continue;   // a draw that is not digested leaves the marks for the next
        const auto made = digester.of(s.render, s.stages, s.inputs, parts.take_key_windows());
        REQUIRE_MESSAGE(made == full_digest(s), step);
    }
}

TEST_CASE("the digest reads again only the windows it is given, and every word of the key lies in one") {
    jet2::device::PixelKeyDigester digester;
    State s = state_of(6);
    const auto before = digester.of(s.render, s.stages, s.inputs, 0);   // the first one reads them all
    CHECK(before == full_digest(s));
    s.render[word::kAlphaTestEnable] ^= 1;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == before);   // not told: the window's share is kept
    const uint32_t told = jet2::device::kWordWindows[word::kAlphaTestEnable];
    CHECK(__builtin_popcount(told) == 1);
    CHECK(digester.of(s.render, s.stages, s.inputs, told) == full_digest(s));
    for (const PixelKeyWords::Range & range : PixelKeyWords::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++)
            CHECK_MESSAGE(jet2::device::kWordWindows[at] != 0, at);
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned at = PixelKeyWords::kStage.first; at < PixelKeyWords::kStage.first + PixelKeyWords::kStage.count; at++)
            CHECK_MESSAGE(jet2::device::kWordWindows[146 + stage * 32 + at] != 0, (stage << 8 | at));
    // a constant of the combiners is of no window
    CHECK(jet2::device::kWordWindows[word::kPsConstant0] == 0);
}

TEST_CASE("a change of the key's inputs reads the fog word again, which DrawPlaced forces with no notice") {
    jet2::device::PixelKeyDigester digester;
    State s = state_of(7);
    s.render[word::kFogEnable] = 1;
    s.inputs[5] = 0;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == full_digest(s));
    s.inputs[5] = 2;   // --no-fog
    s.render[word::kFogEnable] = 0;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == full_digest(s));
    s.inputs[5] = 0;
    s.render[word::kFogEnable] = 1;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == full_digest(s));
}
