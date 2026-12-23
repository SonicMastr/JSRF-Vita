// The DSP56300's numbers. A word is a signed fraction of 24 bits. An accumulator has 56 bits, in three parts: A0 (24,
// the lowest), A1 (24) and A2 (8, which hold what grows past the fraction); here it is an int64_t with its sign
// extended. The product of two words is one bit short of the accumulator's point, so it is doubled.
#pragma once
#include <stdint.h>

namespace jet2audio {

constexpr uint32_t WORD_MASK = 0xFFFFFF;
constexpr uint32_t WORD_SIGN = 0x800000;

// The low 56 bits of a value as a signed number.
inline int64_t Signed56(int64_t value) {
	constexpr int UNUSED = 64 - 56;
	return (int64_t)((uint64_t)value << UNUSED) >> UNUSED;
}

// A word as a signed number.
inline int32_t SignedWord(uint32_t word) {
	constexpr int UNUSED = 32 - 24;
	return (int32_t)(word << UNUSED) >> UNUSED;
}

// The accumulator that a word alone gives: the word in A1, its sign in A2, nothing in A0.
inline int64_t FromWord(uint32_t word) { return (int64_t)SignedWord(word) * (1LL << 24); }

// An accumulator's A1, and the accumulator with another word there.
inline uint32_t MiddleWord(int64_t accumulator) { return (uint32_t)(accumulator >> 24) & WORD_MASK; }
inline int64_t WithMiddleWord(int64_t accumulator, uint32_t word) {
	return accumulator ^ (int64_t)(MiddleWord(accumulator) ^ word) << 24;
}

// The product of two words as fractions.
inline int64_t Product(uint32_t a, uint32_t b) { return 2 * ((int64_t)SignedWord(a) * SignedWord(b)); }

// Whether A2 only repeats the sign: the value fits in A1 and A0. The upper half of the int64_t shows it, which is one
// comparison of a 32-bit processor.
inline bool FitsIn48(int64_t value) {
	const int32_t upper = (int32_t)(value >> 32);
	return upper == (int16_t)upper;
}

// What stands for a value that does not fit: the nearest one that does, of 48 bits or of a word.
constexpr int64_t HIGHEST_48 = (1LL << 47) - 1, LOWEST_48 = -(1LL << 47);
inline int64_t Nearest48(int64_t value) { return value < 0 ? LOWEST_48 : HIGHEST_48; }
constexpr uint32_t HIGHEST_WORD = WORD_SIGN - 1, LOWEST_WORD = WORD_SIGN;
inline uint32_t NearestWord(int64_t value) { return value < 0 ? LOWEST_WORD : HIGHEST_WORD; }

// A value rounded to a multiple of `unit`, a power of two. The middle between two multiples goes to the upper one, or
// with `toEven` to the one that is an even number of units: half a unit less the lowest bit is added to those that
// are to stay below.
inline int64_t RoundTo(int64_t unit, int64_t value, bool toEven) {
	const int64_t stays = toEven && (value & unit) == 0 ? 1 : 0;
	return (value + unit / 2 - stays) & -unit;
}

}  // namespace jet2audio
