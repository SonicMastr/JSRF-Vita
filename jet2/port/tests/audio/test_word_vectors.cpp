// The words four at a time (word_vectors.h) against the processor's arithmetic in 56 bits (gp_math.h).
#include <doctest.h>

#include "random_state.h"
#include "word_vectors.h"

using namespace jet2audio;

namespace {

constexpr int64_t A_WORD = 1LL << 24;   // a word's lowest bit in an accumulator

uint32_t Stored(int64_t accumulator) { return FitsIn48(accumulator) ? MiddleWord(accumulator) : NearestWord(accumulator); }

// Four random words, and the same as a vector of signed numbers.
struct Four {
	uint32_t word[4];
	Ints value;
	explicit Four(audio_test::Random & random) {
		for (uint32_t & w : word) w = random.word();
		value = LoadWords(word);
	}
};

}  // namespace

TEST_CASE("words four at a time: loaded with their sign, stored as the nearest") {
	const uint32_t words[4] = { 0, 0x7FFFFF, 0x800000, 0xFFFFFF };
	const Ints value = LoadWords(words);
	CHECK(value[0] == 0);
	CHECK(value[1] == 8388607);
	CHECK(value[2] == -8388608);
	CHECK(value[3] == -1);
	uint32_t stored[4];
	StoreWords(stored, value + value);
	CHECK(stored[0] == 0);
	CHECK(stored[1] == 0x7FFFFF);
	CHECK(stored[2] == 0x800000);
	CHECK(stored[3] == 0xFFFFFE);
	const Ints far = { INT32_MAX, INT32_MIN, 8388608, -8388609 }, nearest = Nearest(far);
	CHECK(nearest[0] == 8388607);
	CHECK(nearest[1] == -8388608);
	CHECK(nearest[2] == 8388607);
	CHECK(nearest[3] == -8388608);
}

TEST_CASE("products of words four at a time are the processor's") {
	audio_test::Random random(5);
	for (int trial = 0; trial < 200000; trial++) {
		const Four value(random), sum(random), other(random);
		const uint32_t gainWord = random.word(), otherGain = random.word();
		const int32_t gain = SignedWord(gainWord);
		uint32_t scaled[4], added[4], both[4];
		StoreWords(scaled, ScaledDown(value.value, gain));
		StoreWords(added, PlusScaled(sum.value, value.value, gain));
		// two products, rounded once
		const Ints below = LeftOver(value.value, gain) + LeftOver(other.value, SignedWord(otherGain));
		const Ints word = ScaledDown(value.value, gain) + ScaledDown(other.value, SignedWord(otherGain)) + (below >> 23);
		StoreWords(both, RoundedToEven(word, below & BELOW_A_WORD));
		for (int i = 0; i < 4; i++) {
			const int64_t product = Product(value.word[i], gainWord);
			REQUIRE(scaled[i] == Stored(product));
			REQUIRE(added[i] == Stored(RoundTo(A_WORD, FromWord(sum.word[i]) + product, true)));
			REQUIRE(both[i] == Stored(RoundTo(A_WORD, product + Product(other.word[i], otherGain), true)));
		}
	}
}
