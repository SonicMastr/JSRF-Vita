// The record of a draw's state words written where it will lie in the ring (JET2_M61_FLUSH, engine.cpp): the device
// thread is to get the same records as by the way it replaces, over random state, textures, constants and draws, in a
// ring that wraps many times and in one too small for that way.
#include <stdint.h>

#include <random>
#include <string>
#include <vector>

#include "test_engine.h"

using jet2::calls::Mode;
using test::Switched;

namespace {

struct Played {
    std::vector<std::string> calls;
    uint64_t records, record_bytes, state_words, state_word_runs;
    std::array<uint32_t, jet2::calls::kRecordTypeCount> by_type;
};

Played play(uint32_t ring_bytes, const char* into_ring, uint32_t seed) {
    const Switched way("JET2_M61_FLUSH", into_ring);
    test::Platform platform;
    fake::reset();
    jet2::calls::start(jet2::calls::Options{Mode::Thread, ring_bytes}, &platform);
    std::minstd_rand random(seed);
    for (int draw = 0; draw < 4000; draw++) {
        const uint32_t changes = random() % 5;
        for (uint32_t change = 0; change < changes; change++) {
            // most writes on a few words, so that runs form and words are written back to what was sent
            const uint32_t word = random() % 4 == 0 ? random() % jet2::calls::kStateWords : 140 + random() % 12;
            if (word < jet2::calls::kRenderStateWords) {
                D3D__RenderState[word] = random() % 3;
            } else {
                const uint32_t at = word - jet2::calls::kRenderStateWords;
                D3D__TextureState[at / 32][at % 32] = random() % 3;
            }
        }
        if (random() % 4 == 0) D3DDevice_SetTexture(random() % 4, test::pointer(0x1000 + random() % 3 * 16));
        if (random() % 200 == 0) {
            // many words at once
            uint32_t* texture = D3D__TextureState[0];   // the address: every word is marked
            for (uint32_t i = 0; i < jet2::calls::kTextureStateWords; i++) texture[i] = random() % 2;
        }
        if (random() % 8 == 0) {
            const uint32_t constant[4] = {static_cast<uint32_t>(random() % 2), 2, 3, 4};
            D3DDevice_SetVertexShaderConstant(0, constant, 1);
        }
        if (random() % 16 == 0) fake::set_draw_action(static_cast<int>(random() % 3), nullptr, nullptr);
        if (random() % 8 != 0) D3DDevice_DrawVertices(4, 0, 3);
    }
    jet2::calls::stop();
    const jet2::calls::Counters& counters = jet2::calls::counters();
    return {fake::device_lines(), counters.records, counters.record_bytes, counters.state_words,
            counters.state_word_runs, counters.records_by_type};
}

}  // namespace

TEST_CASE("flush record: the state words written into the ring are the records of the staged ones") {
    // 4 KB: a record of every word would be more than half the ring, so the staged way is taken throughout.
    // 16 KB: the ring wraps many times, and the staged way is taken near its end.
    for (const uint32_t ring_bytes : {4096u, 16384u, 1u << 20}) {
        for (const uint32_t seed : {1u, 2u, 3u}) {
            CAPTURE(ring_bytes);
            CAPTURE(seed);
            const Played staged = play(ring_bytes, "0", seed);
            const Played written = play(ring_bytes, "1", seed);
            CHECK(staged.calls.size() > 3000);
            CHECK(written.calls == staged.calls);
            CHECK(written.records == staged.records);
            CHECK(written.record_bytes == staged.record_bytes);
            CHECK(written.state_words == staged.state_words);
            CHECK(written.state_word_runs == staged.state_word_runs);
            CHECK(written.by_type == staged.by_type);
        }
    }
}
