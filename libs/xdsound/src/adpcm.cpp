#include "adpcm.h"

#include <algorithm>
#include <cstring>

namespace xdsound::detail {
namespace {

// The IMA ADPCM tables (IMA Digital Audio Focus and Technical Working Groups, 1992).
constexpr int16_t kStepSizes[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int kIndexSteps[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

// One channel's decoder state: the last sample and the step index.
struct Channel {
    int sample;
    int index;
};

// The IMA expansion as vgmstream's std_ima_expand_nibble does it: the delta is built from the step by shifts, which
// rounds differently from ((2n + 1) * step) / 8.
int16_t expand(Channel& c, int nibble) {
    const int step = kStepSizes[c.index];
    int delta = step >> 3;
    if (nibble & 1) delta += step >> 2;
    if (nibble & 2) delta += step >> 1;
    if (nibble & 4) delta += step;
    if (nibble & 8) delta = -delta;
    c.sample = std::clamp(c.sample + delta, -32768, 32767);
    c.index = std::clamp(c.index + kIndexSteps[nibble], 0, 88);
    return int16_t(c.sample);
}

// The byte holding nibble `n` (0-62) of channel `channel`, and whether it is the high nibble.
uint8_t nibble_byte(const uint8_t* block, int channels, int channel, int n) {
    if (channels == 1) return block[4 + n / 2];
    // Stereo: after the two headers, groups of 4 bytes (8 nibbles) alternate left and right.
    return block[8 + 4 * channel + 8 * (n / 8) + (n % 8) / 2];
}

}  // namespace

void decode_xbox_adpcm_block(const uint8_t* block, int channels, int16_t* out) {
    for (int channel = 0; channel < channels; ++channel) {
        const uint8_t* header = block + 4 * channel;
        int16_t predictor;
        std::memcpy(&predictor, header, 2);
        Channel c{predictor, std::clamp(int(int8_t(header[2])), 0, 88)};
        out[channel] = predictor;
        for (int n = 0; n < int(kAdpcmFramesPerBlock) - 1; ++n) {
            const uint8_t byte = nibble_byte(block, channels, channel, n);
            const int nibble = (n & 1) ? byte >> 4 : byte & 0x0F;
            out[(n + 1) * channels + channel] = expand(c, nibble);
        }
    }
}

}  // namespace xdsound::detail
