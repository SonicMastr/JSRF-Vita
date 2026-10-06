#pragma once
// Xbox ADPCM (WAVEFORMATEX tag 0x0069), the format of most of the game's sound effects (spec M6 §1 census, M6-D4).
#include <cstdint>

namespace xdsound::detail {

constexpr uint16_t kFormatXboxAdpcm = 0x0069;
constexpr uint32_t kAdpcmBlockBytes = 36;       // per channel: a 4-byte header and 32 bytes of nibbles
constexpr uint32_t kAdpcmFramesPerBlock = 64;   // the header sample and 63 nibbles; the block's last nibble is unused

// Decodes one block of `channels` (1 or 2) channels, 36 * channels bytes, into 64 frames of `channels` interleaved
// samples. Per channel the header is an int16 predictor, an int8 step index and a reserved byte; sample 0 is the
// predictor, and samples 1-63 come from nibbles 0-62, low nibble first, by the IMA rule (vgmstream decode_xbox_ima).
// A stereo block holds both headers, then 4-byte groups of nibbles alternating left and right.
void decode_xbox_adpcm_block(const uint8_t* block, int channels, int16_t* out);

}  // namespace xdsound::detail
