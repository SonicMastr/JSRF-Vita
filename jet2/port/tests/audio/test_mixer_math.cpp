// The vector forms of the mixer's inner loops (mixer_math.h) against their plain forms.
#include <math.h>

#include <algorithm>
#include <vector>

#include <doctest.h>

#include "mixer_math.h"

using namespace jet2audio;

namespace {

struct Random {  // xorshift64
	uint64_t state;
	explicit Random(uint64_t seed) : state(seed * 0x9E3779B97F4A7C15ULL + 1) {}
	uint32_t next() {
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		return (uint32_t)(state >> 11);
	}
	uint32_t below(uint32_t n) { return next() % n; }
};

float Uniform(Random & random, float low, float high) {
	return low + (high - low) * (float)(random.next() % 1000001) / 1000000.0f;
}

}  // namespace

TEST_CASE("the vector conversion to 24 bits matches lrintf and saturation") {
	// a full scale of 2^23, to the nearest integer (the even one of two as near) that 24 bits hold
	auto plain = [](float v) {
		constexpr double FULL = 1 << 23;
		return (int)std::min(std::max(nearbyint(v * FULL), -FULL), FULL - 1);
	};
	Random random(11);
	std::vector<float> in;
	for (float edge : { 0.0f, 1.0f, -1.0f, 0.999999f, -0.999999f, 2.0f, -2.0f, 0.5f / 8388608.0f, 1.5f / 8388608.0f,
		     2.5f / 8388608.0f, -0.5f / 8388608.0f, -1.5f / 8388608.0f, -2.5f / 8388608.0f, 4194304.5f / 8388608.0f,
		     4194305.5f / 8388608.0f, -4194305.5f / 8388608.0f, 8388606.5f / 8388608.0f, -8388607.5f / 8388608.0f })
		in.push_back(edge);
	for (int i = 0; i < 200000; i++) {
		int32_t n = (int32_t)(random.next() % 20000000) - 10000000;
		in.push_back(((float)n + (i % 3 ? 0.5f : 0.25f)) / 8388608.0f);
		in.push_back(Uniform(random, -1.5f, 1.5f));
	}
	while (in.size() % 32) in.push_back(0);
	std::vector<uint32_t> out(in.size());
	for (size_t i = 0; i < in.size(); i += 32) To24Scaled(&in[i], 1.0f, &out[i], 32);
	for (size_t i = 0; i < in.size(); i++) {
		INFO("value " << in[i] * 8388608.0f);
		REQUIRE(out[i] == ((uint32_t)plain(in[i]) & 0xFFFFFF));
	}
}

TEST_CASE("the limiter's lowest of its look-ahead") {
	Random random(3);
	float wanted[64];
	for (int trial = 0; trial < 1000; trial++) {
		for (float & w : wanted) w = Uniform(random, 0, 1);
		if (trial % 7 == 0) wanted[random.below(64)] = -0.0f;
		float lowest = 1.0f;
		for (float w : wanted) lowest = w < lowest ? w : lowest;
		CHECK(Lowest64(wanted) == lowest);
	}
}
