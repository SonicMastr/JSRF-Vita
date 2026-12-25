// What a voice of the mixer keeps between two mix blocks (voice_cache.h): the bytes its decoded ADPCM block came
// from, and the step of its last pitch register. Both may only say "the same" when computing again would give exactly
// what is kept.
#include <math.h>
#include <string.h>

#include <vector>

#include <doctest.h>

#include "voice_cache.h"

using namespace jet2audio;

namespace {

constexpr uint32_t BLOCK_BYTES = DecodedFrom::kBlockBytes;  // of one channel

// Blocks of `channels` channels. Every byte differs from the one 36 before it, so no block is like its neighbour.
std::vector<uint8_t> Blocks(uint32_t blocks, uint32_t channels) {
	std::vector<uint8_t> data(blocks * channels * BLOCK_BYTES);
	for (size_t i = 0; i < data.size(); i++) data[i] = (uint8_t)(i * 7 + 1);
	return data;
}

bool Still(const DecodedFrom & from, const std::vector<uint8_t> & data, long long block, uint32_t channels) {
	return from.still(data.data(), (uint32_t)data.size(), block, channels);
}

bool SameBits(double a, double b) { return memcmp(&a, &b, sizeof a) == 0; }

}  // namespace

TEST_CASE("the block the remembered bytes are at is still decoded") {
	std::vector<uint8_t> data = Blocks(4, 1);
	DecodedFrom from;
	CHECK_FALSE(Still(from, data, 2, 1));  // nothing remembered yet
	from.remember(&data[2 * BLOCK_BYTES], 1);
	CHECK(Still(from, data, 2, 1));
	CHECK_FALSE(Still(from, data, 1, 1));  // another block's bytes
}

TEST_CASE("a changed byte of the block is seen, the first and the last included") {
	for (uint32_t changed : { 0u, BLOCK_BYTES - 1, BLOCK_BYTES / 2 }) {
		std::vector<uint8_t> data = Blocks(4, 1);
		DecodedFrom from;
		from.remember(&data[2 * BLOCK_BYTES], 1);
		data[2 * BLOCK_BYTES + changed] ^= 1;
		INFO("byte " << changed);
		CHECK_FALSE(Still(from, data, 2, 1));
	}
}

TEST_CASE("bytes outside the block do not matter") {
	std::vector<uint8_t> data = Blocks(4, 1);
	DecodedFrom from;
	from.remember(&data[2 * BLOCK_BYTES], 1);
	data[2 * BLOCK_BYTES - 1] ^= 1;
	data[3 * BLOCK_BYTES] ^= 1;
	CHECK(Still(from, data, 2, 1));
}

TEST_CASE("no block, no data, or a block past the data's end") {
	std::vector<uint8_t> data = Blocks(4, 1);
	DecodedFrom from;
	from.remember(&data[2 * BLOCK_BYTES], 1);
	const uint32_t end = 3 * BLOCK_BYTES;  // where block 2 ends
	CHECK_FALSE(Still(from, data, -1, 1));
	CHECK_FALSE(from.still(nullptr, (uint32_t)data.size(), 2, 1));
	CHECK_FALSE(from.still(data.data(), end - 1, 2, 1));
	CHECK(from.still(data.data(), end, 2, 1));
}

TEST_CASE("another channel count is another block") {
	std::vector<uint8_t> data = Blocks(4, 2);
	DecodedFrom stereo;
	stereo.remember(data.data(), 2);
	CHECK(Still(stereo, data, 0, 2));
	CHECK_FALSE(Still(stereo, data, 0, 1));  // the same first 36 bytes, but decoded as two channels
	DecodedFrom mono;
	mono.remember(data.data(), 1);
	CHECK(Still(mono, data, 0, 1));
	CHECK_FALSE(Still(mono, data, 0, 2));
}

TEST_CASE("more than two channels are never kept") {
	std::vector<uint8_t> data = Blocks(4, 3);
	DecodedFrom from;
	from.remember(data.data(), 1);
	from.remember(data.data(), 3);  // drops what was kept
	CHECK(from.size == 0);
	CHECK_FALSE(Still(from, data, 0, 3));
	CHECK_FALSE(Still(from, data, 0, 1));
}

TEST_CASE("both channels of a stereo block are compared") {
	for (uint32_t changed : { BLOCK_BYTES, 2 * BLOCK_BYTES - 1 }) {
		std::vector<uint8_t> data = Blocks(3, 2);
		DecodedFrom from;
		from.remember(&data[2 * BLOCK_BYTES], 2);
		CHECK(Still(from, data, 1, 2));
		data[2 * BLOCK_BYTES + changed] ^= 1;
		INFO("byte " << changed);
		CHECK_FALSE(Still(from, data, 1, 2));
	}
}

TEST_CASE("the pitch step is pow's, bit for bit, computed or kept") {
	PitchStep first;
	CHECK(SameBits(first.of(0), pow(2.0, 0.0)));  // register 0 as the very first call
	PitchStep kept;
	for (long reg = -0x7FFF; reg <= 0x1FFF; reg += 37) {
		double expected = pow(2.0, reg / 4096.0);
		INFO("register " << reg);
		CHECK(SameBits(kept.of(reg), expected));
		CHECK(SameBits(kept.of(reg), expected));
	}
}

TEST_CASE("the step of the same register is not computed again") {
	PitchStep kept;
	kept.of(1234);
	kept.step = 42.0;  // not the formula's value: it comes back only if nothing is computed
	CHECK(kept.of(1234) == 42.0);
	CHECK(kept.of(1235) != 42.0);  // another register is
}

TEST_CASE("the comparison in words finds every changed byte, in data that is not aligned") {
	for (uint32_t channels : { 1u, 2u }) {
		for (uint32_t changed = 0; changed < channels * BLOCK_BYTES; changed++) {
			std::vector<uint8_t> data = Blocks(4, channels);
			data.insert(data.begin(), 0);  // the data need not be aligned
			DecodedFrom from;
			from.remember(&data[1 + 2 * channels * BLOCK_BYTES], channels);
			const uint32_t bytes = 4 * channels * BLOCK_BYTES;
			CHECK(from.still(data.data() + 1, bytes, 2, channels));
			CHECK_FALSE(from.still(data.data() + 1, bytes, 1, channels));
			CHECK_FALSE(from.still(data.data() + 1, bytes, -1, channels));
			CHECK_FALSE(from.still(data.data() + 1, 3 * channels * BLOCK_BYTES - 1, 2, channels));
			data[1 + 2 * channels * BLOCK_BYTES + changed] ^= 0x10;
			INFO("byte " << changed << " of " << channels << " channels");
			CHECK_FALSE(from.still(data.data() + 1, bytes, 2, channels));
		}
	}
}
