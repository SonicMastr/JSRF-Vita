// Where a voice's resampler stands for each of the 32 output samples of a mix block, worked out in fixed point.
//
// Jet2 (host/sound.cpp's MixVoice) adds the pitch step to a double and takes the whole frames off it for one sample at a
// time: every sample then moves values between the VFP and the core registers of the Cortex-A9, which stalls it. Here the
// fraction of a frame is a 64-bit number of 2^-64 and a step is whole frames and such a fraction, so a sample costs two
// integer additions. A step is a double of 2^-8 to 4, whose last bit is worth no less than 2^-60: it is exact in this
// form, and so is every sum of steps. The voice keeps its fraction as the double it had (b.fraction): the old way and
// this one may take turns on the same voice. Jet2's sums round their last bit, these do not: after an hour of a voice
// the two are some 1e-8 of a frame apart, with the same play cursor after every block
// (tests/audio/test_voice_position.cpp follows both).
#pragma once
#include <stdint.h>

namespace jet2audio {

constexpr int POSITIONS = 32;                // host/sound.cpp's FRAME: the output samples of a mix block
constexpr double TWO_32 = 4294967296.0;      // 2^32
constexpr double BELOW_ONE = 0x1.fffffffffffffp-1;   // the largest double under 1

// A fraction of a frame, 0 to under 1, in units of 2^-64. Exact for every double of 2^-11 and more; a smaller one
// loses bits below 2^-64.
inline uint64_t Fraction64(double fraction) {
	const double high = fraction * TWO_32;
	const uint32_t upper = static_cast<uint32_t>(high);
	const uint32_t lower = static_cast<uint32_t>((high - upper) * TWO_32);
	return static_cast<uint64_t>(upper) << 32 | lower;
}

// The fraction as a double again, rounded to the nearest; under 1, as a voice keeps it.
inline double FromFraction64(uint64_t fraction) {
	const double value = static_cast<uint32_t>(fraction >> 32) * (1.0 / TWO_32) +
		static_cast<uint32_t>(fraction) * (1.0 / TWO_32 / TWO_32);
	return value < 1.0 ? value : BELOW_ONE;
}

struct PositionStep {
	uint32_t whole;       // whole frames a sample of the output
	uint64_t fraction;    // and the rest, in 2^-64 of a frame

	explicit PositionStep(double step) : whole(static_cast<uint32_t>(step)), fraction(Fraction64(step - whole)) {}
};

// The 32 positions of a mix block, from a start at `fraction` of a frame.
struct Positions {
	uint32_t frames[POSITIONS];    // whole frames passed before output i
	uint32_t phase[POSITIONS];     // the kernel's row: the top 6 bits of the fraction (RESAMPLER_PHASES is 64)
	uint32_t between[POSITIONS];   // how far from that row to the next, in 2^-32
	uint32_t endFrames;            // whole frames passed after the last output
	uint64_t endFraction;
};

inline void WalkPositions(uint64_t fraction, const PositionStep & step, Positions & out) {
	uint32_t frames = 0;
	for (int i = 0; i < POSITIONS; i++) {
		out.frames[i] = frames;
		out.phase[i] = static_cast<uint32_t>(fraction >> 58);
		out.between[i] = static_cast<uint32_t>(fraction >> 26);   // the 32 bits below the phase's six
		const uint64_t sum = fraction + step.fraction;
		frames += step.whole + (sum < fraction);   // the carry is a whole frame
		fraction = sum;
	}
	out.endFrames = frames;
	out.endFraction = fraction;
}

}  // namespace jet2audio
