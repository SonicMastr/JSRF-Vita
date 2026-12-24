// What a voice of Jet2's mixer (host/sound.cpp, edited by audio/sound_patches.py) keeps from one mix block of 32 output
// samples to the next, instead of computing it again in each. Jet2 decoded the voice's current ADPCM block again,
// because the game may have refilled the buffer since, and called pow for its pitch. Each result is kept here for as
// long as what it was made from is unchanged, so the output is the same. Header only, without Jet2's types
// (tests/audio/test_voice_cache.cpp).
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace jet2audio {

// The source bytes a voice's decoded ADPCM block came from. A block is 36 bytes a channel; the decoder reads one or
// two channels' worth interleaved, so mono and stereo (36 and 72 bytes) are kept and anything else never is. What it
// decodes depends on those bytes and the channel count alone: a block starts with its own first sample and step index.
struct DecodedFrom {
	static constexpr uint32_t kBlockBytes = 36;
	uint8_t bytes[2 * kBlockBytes];
	uint32_t size = 0;  // 0: nothing kept

	// DecodeBlock calls this with the block's first byte, before it reads the block: a byte the game writes in between
	// then differs from the one kept, and the block is decoded again.
	void remember(const uint8_t * source, uint32_t channels) {
		size = channels == 1 || channels == 2 ? channels * kBlockBytes : 0;
		memcpy(bytes, source, size);
	}

	// True when block `block` of a buffer of `data_bytes` bytes with `channels` channels still holds exactly the bytes
	// remembered, so the decoded samples are still right. False for no block (-1), no data, a block past the data's
	// end, another channel count, or any differing byte.
	bool still(const uint8_t * data, uint32_t data_bytes, long long block, uint32_t channels) const {
		if (!size || size != channels * kBlockBytes || block < 0 || !data) return false;
		if ((block + 1) * size > data_bytes) return false;
		return memcmp(data + block * size, bytes, size) == 0;
	}

	// The same answer, comparing a word at a time in place of memcmp's call (the data need not be aligned: memcpy is
	// a single load with -munaligned-access).
	bool stillWords(const uint8_t * data, uint32_t data_bytes, long long block, uint32_t channels) const {
		if (!size || size != channels * kBlockBytes || block < 0 || !data) return false;
		if ((block + 1) * size > data_bytes) return false;
		const uint8_t * now = data + block * size;
		uint32_t differ = 0;
		for (uint32_t i = 0; i < size; i += 4) {
			uint32_t a, b;
			memcpy(&a, now + i, sizeof a);
			memcpy(&b, bytes + i, sizeof b);
			differ |= a ^ b;
		}
		return differ == 0;
	}
};

// 2^(register / 4096), the frames of its own a voice takes for one of the output, for the last register asked.
struct PitchStep {
	long reg = 0x7FFFFFFF;  // no register has this value: it is clamped to -0x7FFF..0x1FFF
	double step = 0.0;

	double of(long pitch_register) {
		if (pitch_register != reg) {
			reg = pitch_register;
			step = pow(2.0, pitch_register / 4096.0);  // the same expression as Jet2's
		}
		return step;
	}
};

}  // namespace jet2audio
