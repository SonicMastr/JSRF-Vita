// The Xbox ADPCM decoder (spec M6-D4) on hand-made blocks, worked with the IMA step and index tables.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "adpcm.h"

using namespace xdsound::detail;

namespace {

// A channel header: int16 predictor, int8 step index, a reserved byte.
void header(uint8_t* at, int16_t predictor, int8_t index) {
    std::memcpy(at, &predictor, 2);
    at[2] = uint8_t(index);
    at[3] = 0;
}

}  // namespace

TEST_CASE("Xbox ADPCM: 64 samples per mono block, the header sample first, low nibble first") {
    uint8_t block[36] = {};
    header(block, 1000, 0);
    block[4] = 0x71;   // nibbles 1, then 7
    block[5] = 0x08;   // nibbles 8, then 0
    int16_t out[64];
    decode_xbox_adpcm_block(block, 1, out);
    CHECK(out[0] == 1000);   // the header sample
    // Nibble 1 at step 7 (index 0): delta = 7>>3 + 7>>2 = 1; the index would drop to -1 and is clamped to 0.
    CHECK(out[1] == 1001);
    // Nibble 7 at step 7: delta = 0 + 1 + 3 + 7 = 11; index 0 + 8 = 8 (step 16).
    CHECK(out[2] == 1012);
    // Nibble 8 at step 16: delta = 16>>3 = 2, negated by bit 3; index 7 (step 14).
    CHECK(out[3] == 1010);
    // Nibble 0 at step 14: delta = 1; index 6 (step 13). Then nibble 0 keeps adding step>>3 while the index falls:
    // steps 13, 12, 11, 10, 9, 8 add 1 each, and step 7 adds 0, so the samples settle at 1017.
    CHECK(out[4] == 1011);
    const int16_t settling[7] = {1012, 1013, 1014, 1015, 1016, 1017, 1017};
    for (int i = 0; i < 7; ++i) CHECK(out[5 + i] == settling[i]);
    CHECK(out[63] == 1017);   // the 64th sample comes from nibble 62; nibble 63 is unused
}

TEST_CASE("Xbox ADPCM: the predictor is clamped to int16 and the step index to 0-88") {
    uint8_t block[36] = {};
    header(block, 32000, 88);   // step 32767
    block[4] = 0xF7;            // nibbles 7, then 15
    int16_t out[64];
    decode_xbox_adpcm_block(block, 1, out);
    // Nibble 7 at step 32767: delta = 4095 + 8191 + 16383 + 32767 = 61436 -> 93436, clamped to 32767; index 88 + 8
    // stays 88.
    CHECK(out[1] == 32767);
    // Nibble 15: the same delta, negated: 32767 - 61436 = -28669.
    CHECK(out[2] == -28669);
    header(block, -32768, 88);
    block[4] = 0x0F;            // nibble 15, then 0
    decode_xbox_adpcm_block(block, 1, out);
    CHECK(out[1] == -32768);    // -32768 - 61436, clamped
}

TEST_CASE("Xbox ADPCM: a stereo block has both headers, then 4-byte nibble groups alternating left and right") {
    uint8_t block[72] = {};
    header(block, 100, 0);
    header(block + 4, -100, 0);
    std::memset(block + 8, 0x11, 4);    // left group 0: eight nibbles 1 (+1 each at step 7)
    std::memset(block + 12, 0x99, 4);   // right group 0: eight nibbles 9 (-1 each)
    int16_t out[128];                   // 64 frames, left and right interleaved
    decode_xbox_adpcm_block(block, 2, out);
    CHECK(out[0] == 100);
    CHECK(out[1] == -100);
    CHECK(out[2] == 101);
    CHECK(out[3] == -101);
    CHECK(out[16] == 108);    // frame 8: the eighth nibble of group 0
    CHECK(out[17] == -108);
    CHECK(out[18] == 108);    // frame 9: group 1 holds nibbles 0 (delta 0 at step 7)
    CHECK(out[19] == -108);
    CHECK(out[126] == 108);
    CHECK(out[127] == -108);
}
