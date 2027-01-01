// The DSP56300's words (gp_math.h) four at a time, as signed numbers in the lanes of a vector: NEON on the Vita, and the
// same results in plain C++ for the tests on the PC.
//
// A product of two words, as fractions, is a word and 23 bits below it. ScaledDown gives the word, LeftOver the 23 bits;
// with both, 32-bit lanes do what the processor does in 56 bits.
#pragma once
#include <stdint.h>
#include <string.h>

#include "gp_math.h"
#include "mixer_math.h"

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace jet2audio {

typedef uint32_t Uints __attribute__((vector_size(16)));

constexpr int32_t BELOW_A_WORD = 0x7FFFFF;   // the 23 bits

inline Ints LoadWords(const uint32_t * from) {
	Ints words;
	memcpy(&words, from, sizeof words);
	return (words << 8) >> 8;
}

// The nearest number that fits in a word.
inline Ints Nearest(Ints value) {
#ifdef __ARM_NEON
	return (Ints)vshrq_n_s32(vqshlq_n_s32((int32x4_t)value, 8), 8);
#else
	const Ints high = { 0x7FFFFF, 0x7FFFFF, 0x7FFFFF, 0x7FFFFF }, low = ~high;
	value = value > high ? high : value;
	return value < low ? low : value;
#endif
}

// Stores the nearest words.
inline void StoreWords(uint32_t * to, Ints value) {
#ifdef __ARM_NEON
	// the saturating shift leaves the word at the top, and the shift back brings zeros above it
	vst1q_u32(to, vshrq_n_u32(vreinterpretq_u32_s32(vqshlq_n_s32((int32x4_t)value, 8)), 8));
#else
	const Ints words = Nearest(value) & (int32_t)WORD_MASK;
	memcpy(to, &words, sizeof words);
#endif
}

// value * gain, rounded down to a word. Both are words; -1 times -1 is 1, which does not fit in one.
inline Ints ScaledDown(Ints value, int32_t gain) {
#ifdef __ARM_NEON
	// the high half of the doubled product: (value * 2^8 * gain * 2) >> 32
	return (Ints)vqdmulhq_n_s32(vshlq_n_s32((int32x4_t)value, 8), gain);
#else
	Ints scaled;
	for (int i = 0; i < 4; i++) scaled[i] = (int32_t)(((int64_t)value[i] * gain) >> 23);
	return scaled;
#endif
}

// What ScaledDown rounded away, in units of 2^-23 of a word.
inline Ints LeftOver(Ints value, int32_t gain) {
	return (Ints)((Uints)value * (uint32_t)gain) & BELOW_A_WORD;
}

// A word and 23 bits below it, rounded to the nearest word; the middle between two goes to the even one.
inline Ints RoundedToEven(Ints word, Ints below) {
	// more than half, or half and the word is odd: the sum reaches 2^23
	return word + ((below + (word & 1) + (BELOW_A_WORD >> 1)) >> 23);
}

// sum + value * gain, rounded to the nearest word: the processor's MACR.
inline Ints PlusScaled(Ints sum, Ints value, int32_t gain) {
	return RoundedToEven(sum + ScaledDown(value, gain), LeftOver(value, gain));
}

}  // namespace jet2audio
