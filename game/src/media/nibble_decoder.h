#pragma once
// 0x00144F60: the integer stereo nibble predictor, selected by 0x00145540 when *0x002615B0 == 0.
// 0x00143A7F-0x00143A9B pushes eight dwords and discards 0x20 bytes after the call; both exits use plain RET.
// Stack arguments: encoded, block_count, left_pcm, left_history, right_pcm, right_history, coefficient1,
// coefficient2. EAX is the whole result; coefficients use only their signed low words (0x00144FE1, 0x00144FF0).
#include <cstdint>

namespace game::media {

// Host byte pointers keep unaligned buffers and overlapping ranges representable (AGENTS, game-core convention).
// A channel's history is four bytes: newest signed word at +0, previous signed word at +2 (0x00144F6D-0x00144F8D).
// Each pair has two 18-byte blocks (big-endian scale word, 16 nibble bytes) and emits 32 words per channel.
// Counts are signed dword bit patterns. Normal completion returns the original count, including odd/nonpositive
// values; a marker in either block returns twice the completed pair count without flushing history (0x00145201).
uint32_t decode_stereo_nibbles(const uint8_t* encoded, uint32_t block_count, uint8_t* left_pcm,
                               uint8_t* left_history, uint8_t* right_pcm, uint8_t* right_history,
                               uint32_t coefficient1, uint32_t coefficient2);

}  // namespace game::media
