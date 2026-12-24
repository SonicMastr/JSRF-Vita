// The resampler's position in fixed point (voice_position.h) against the sums of doubles of Jet2's MixVoice, over an
// hour of each of several pitches: the same play cursor after every mix block, and the fraction a voice keeps within a
// ten millionth of a frame. What differs is Jet2's own rounding, a part in 2^53 each step, which adds up to some 1e-8 of
// a frame in the hour: a sample that close to the edge of a frame or of a kernel row may take the one beside it, where
// the interpolated weights are the same to as little.
#include <math.h>

#include <initializer_list>

#include <doctest.h>

#include "voice_position.h"

using namespace jet2audio;

namespace {

double StepOf(long pitch_register) { return pow(2.0, pitch_register / 4096.0); }  // as host/sound.cpp has it

// Follows `blocks` mix blocks both ways. Returns the worst difference of the fraction, in frames.
double Follow(long pitch_register, long blocks) {
	const double step = StepOf(pitch_register);
	const PositionStep fixed(step);
	double fraction = 0.0, kept = 0.0, worst = 0.0;  // Jet2's, and what the voice keeps the new way
	long long cursor = 0, keptCursor = 0;
	long otherRows = 0;
	for (long block = 0; block < blocks; block++) {
		Positions positions;
		WalkPositions(Fraction64(kept), fixed, positions);
		for (int i = 0; i < POSITIONS; i++) {
			const bool same = keptCursor + positions.frames[i] == cursor &&
				positions.phase[i] == static_cast<uint32_t>(fraction * 64);
			if (!same) otherRows++;
			fraction += step;
			while (fraction >= 1.0) {
				fraction -= 1.0;
				cursor++;
			}
		}
		keptCursor += positions.endFrames;
		kept = FromFraction64(positions.endFraction);
		REQUIRE(keptCursor == cursor);  // what GetCurrentPosition reads
		worst = fmax(worst, fabs(kept - fraction));
	}
	// those within the difference of a row's edge: some tens of 170 million
	CHECK(otherRows < 1000);
	return worst;
}

}  // namespace

TEST_CASE("an hour of positions is Jet2's, sample for sample") {
	constexpr long HOUR = 3600L * 1500;  // mix blocks
	// 22.05, 44.1 and 32 kHz at 48 kHz, the source's own rate, the lowest and the highest register, an odd one
	for (long reg : { -4597L, -501L, -2396L, 0L, 8191L, -32767L, 1234L }) {
		INFO("pitch register " << reg);
		CHECK(Follow(reg, HOUR) < 1e-7);
	}
}

TEST_CASE("a fraction goes there and back") {
	for (double f : { 0.0, 0.5, 0.25, 1.0 / 3, 0x1.fffffffffffffp-1, 0x1p-11, 0.999, 1e-3 }) {
		INFO(f);
		CHECK(FromFraction64(Fraction64(f)) == f);
	}
	CHECK(FromFraction64(~uint64_t(0)) < 1.0);
}

TEST_CASE("a step is whole frames and the rest") {
	const PositionStep step(StepOf(8191));
	CHECK(step.whole == 3);
	CHECK(step.fraction == Fraction64(StepOf(8191) - 3.0));
	CHECK(PositionStep(1.0).whole == 1);
	CHECK(PositionStep(1.0).fraction == 0);
}
