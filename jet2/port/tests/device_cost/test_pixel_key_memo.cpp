// The pixel shader found by the words it is made from (pixel_key_memo.h).
#include "doctest.h"

#include <stdint.h>

#include <vector>

#include "pixel_key_memo.h"

using jet2::device::PixelKeyMemo;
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

const void * found(const PixelKeyMemo & memo, const State & s) { return memo.find(s.render, s.stages, s.inputs); }
void put(PixelKeyMemo & memo, const State & s, const void * shader) { memo.put(s.render, s.stages, s.inputs, shader); }

}  // namespace

TEST_CASE("a state seen before gives its shader, and a change of any word the key is made from does not") {
    static PixelKeyMemo memo;
    const State s = state_of(1);
    int shader = 0;
    CHECK(found(memo, s) == nullptr);
    put(memo, s, &shader);
    CHECK(found(memo, s) == &shader);
    for (const PixelKeyMemo::Range & range : PixelKeyMemo::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++) {
            State changed = s;
            changed.render[at] ^= 0x100;
            CHECK_MESSAGE(found(memo, changed) != &shader, at);
        }
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned at = PixelKeyMemo::kStage.first; at < PixelKeyMemo::kStage.first + PixelKeyMemo::kStage.count; at++) {
            State changed = s;
            changed.stages[stage * 32 + at] ^= 1;
            CHECK_MESSAGE(found(memo, changed) != &shader, (stage << 8 | at));
        }
    for (unsigned input = 0; input < 6; input++) {
        State changed = s;
        changed.inputs[input] ^= 1;
        CHECK_MESSAGE(found(memo, changed) != &shader, input);
    }
    // a constant of the combiners, which no key is made from
    State changed = s;
    changed.render[word::kPsConstant0]++;
    changed.stages[word::kAddressU]++;
    CHECK(found(memo, changed) == &shader);
}

TEST_CASE("states that alternate are both found, and only the words of the state put are believed") {
    static PixelKeyMemo memo;
    const State a = state_of(2);
    State b = a;
    b.render[word::kAlphaTestEnable] ^= 1;   // the same set: the words that choose it are as a's
    int shader_a = 0, shader_b = 0;
    put(memo, a, &shader_a);
    put(memo, b, &shader_b);
    for (int i = 0; i < 3; i++) {
        CHECK(found(memo, a) == &shader_a);
        CHECK(found(memo, b) == &shader_b);
    }
    State c = a;
    c.render[word::kFogEnable] ^= 1;
    int shader_c = 0;
    put(memo, c, &shader_c);
    CHECK(found(memo, c) == &shader_c);
    CHECK((found(memo, a) == &shader_a) + (found(memo, b) == &shader_b) == 1);
}

TEST_CASE("the digest of a state is the same for the same words, and another for a change of any word of the key") {
    using jet2::device::pixel_key_digest;
    const State s = state_of(3);
    const auto digest = pixel_key_digest(s.render, s.stages, s.inputs);
    CHECK(pixel_key_digest(s.render, s.stages, s.inputs) == digest);
    for (const PixelKeyMemo::Range & range : PixelKeyMemo::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++)
            for (uint32_t flip : { 1u, 0x80000000u }) {
                State changed = s;
                changed.render[at] ^= flip;
                CHECK_MESSAGE(!(pixel_key_digest(changed.render, changed.stages, changed.inputs) == digest), at);
            }
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned at = PixelKeyMemo::kStage.first; at < PixelKeyMemo::kStage.first + PixelKeyMemo::kStage.count; at++) {
            State changed = s;
            changed.stages[stage * 32 + at] += 1;
            CHECK_MESSAGE(!(pixel_key_digest(changed.render, changed.stages, changed.inputs) == digest), (stage << 8 | at));
        }
    for (unsigned input = 0; input < 6; input++) {
        State changed = s;
        changed.inputs[input] ^= 1;
        CHECK_MESSAGE(!(pixel_key_digest(changed.render, changed.stages, changed.inputs) == digest), input);
    }
}

TEST_CASE("the digest reads no word that is not of the key") {
    using jet2::device::pixel_key_digest;
    const State s = state_of(4);
    const auto digest = pixel_key_digest(s.render, s.stages, s.inputs);
    State changed = s;
    for (unsigned at = 0; at < 146; at++) {
        bool listed = false;
        for (const PixelKeyMemo::Range & range : PixelKeyMemo::kRender)
            listed = listed || (at >= range.first && at < unsigned(range.first) + range.count);
        if (!listed) changed.render[at] += 12345;
    }
    for (unsigned at = 0; at < 128; at++)
        if (at % 32 < PixelKeyMemo::kStage.first || at % 32 >= PixelKeyMemo::kStage.first + PixelKeyMemo::kStage.count)
            changed.stages[at] += 999;
    CHECK(pixel_key_digest(changed.render, changed.stages, changed.inputs) == digest);
}

TEST_CASE("the states put by their digests are found by them, and alternating ones both stay") {
    using jet2::device::pixel_key_digest;
    static jet2::device::PixelDigestMemo memo;
    const State a = state_of(5);
    State b = a;
    b.render[word::kAlphaTestEnable] ^= 1;
    const auto da = pixel_key_digest(a.render, a.stages, a.inputs), db = pixel_key_digest(b.render, b.stages, b.inputs);
    CHECK(memo.find(da) == nullptr);
    static int shader_a, shader_b;   // the memo above keeps their addresses
    memo.put(da, &shader_a);
    memo.put(db, &shader_b);
    for (int i = 0; i < 3; i++) {
        CHECK(memo.find(da) == &shader_a);
        CHECK(memo.find(db) == &shader_b);
    }
}

// JET2_M47_DIGEST: the digest made again only for the windows written since the last one.

TEST_CASE("the digest made window by window is the full one, whatever was written and however often it is asked") {
    using jet2::device::pixel_key_digest;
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
        REQUIRE_MESSAGE(made == pixel_key_digest(s.render, s.stages, s.inputs), step);
    }
}

TEST_CASE("the digest reads again only the windows it is given, and every word of the key lies in one") {
    using jet2::device::pixel_key_digest;
    jet2::device::PixelKeyDigester digester;
    State s = state_of(6);
    const auto before = digester.of(s.render, s.stages, s.inputs, 0);   // the first one reads them all
    CHECK(before == pixel_key_digest(s.render, s.stages, s.inputs));
    s.render[word::kAlphaTestEnable] ^= 1;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == before);   // not told: the window's share is kept
    const uint32_t told = jet2::device::kWordWindows[word::kAlphaTestEnable];
    CHECK(__builtin_popcount(told) == 1);
    CHECK(digester.of(s.render, s.stages, s.inputs, told) == pixel_key_digest(s.render, s.stages, s.inputs));
    for (const PixelKeyMemo::Range & range : PixelKeyMemo::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++)
            CHECK_MESSAGE(jet2::device::kWordWindows[at] != 0, at);
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned at = PixelKeyMemo::kStage.first; at < PixelKeyMemo::kStage.first + PixelKeyMemo::kStage.count; at++)
            CHECK_MESSAGE(jet2::device::kWordWindows[146 + stage * 32 + at] != 0, (stage << 8 | at));
    // a constant of the combiners is of no window
    CHECK(jet2::device::kWordWindows[word::kPsConstant0] == 0);
}

TEST_CASE("a change of the key's inputs reads the fog word again, which DrawPlaced forces with no notice") {
    using jet2::device::pixel_key_digest;
    jet2::device::PixelKeyDigester digester;
    State s = state_of(7);
    s.render[word::kFogEnable] = 1;
    s.inputs[5] = 0;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == pixel_key_digest(s.render, s.stages, s.inputs));
    s.inputs[5] = 2;   // --no-fog
    s.render[word::kFogEnable] = 0;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == pixel_key_digest(s.render, s.stages, s.inputs));
    s.inputs[5] = 0;
    s.render[word::kFogEnable] = 1;
    CHECK(digester.of(s.render, s.stages, s.inputs, 0) == pixel_key_digest(s.render, s.stages, s.inputs));
}
