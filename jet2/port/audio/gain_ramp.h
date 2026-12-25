// The mixer's loops after a voice's samples are made (host/sound.cpp's MixVoice and Frame, host/spatial.cpp) in vector
// registers: a volume ramping into a mix bin, a 3D voice's low passes, the fold of the game's six speaker channels into
// two, and the limiter while it has nothing to do.
#pragma once
#include <stdint.h>

#include "mixer_math.h"

namespace jet2audio {

constexpr int RAMP_SAMPLES = 32;   // host/sound.cpp's FRAME
typedef float Stereo __attribute__((vector_size(8)));

// The gains of the first four samples: Jet2 adds delta to the gain before each sample.
inline Floats RampStart(float gain, float delta) {
	const float first = gain + delta, second = first + delta, third = second + delta, fourth = third + delta;
	const Floats gains = { first, second, third, fourth };
	return gains;
}

// to[i] += from[i] * the gain ramping from `gain` by delta. The gains are made four at a time, so a ramp's may differ
// from a plain loop's in their last bit; a constant gain (delta 0) is exact.
inline void AddRamp(float * to, const float * from, float gain, float delta) {
	Floats gains = RampStart(gain, delta);
	const float step = 4.0f * delta;
	for (int i = 0; i < RAMP_SAMPLES; i += 4) {
		const Floats mixed = LoadFloats(to + i) + LoadFloats(from + i) * gains;
		memcpy(to + i, &mixed, sizeof mixed);
		gains += step;
	}
}

// out[i] = from[i] * the ramping gain.
inline void RampInto(float * out, const float * from, float gain, float delta) {
	Floats gains = RampStart(gain, delta);
	const float step = 4.0f * delta;
	for (int i = 0; i < RAMP_SAMPLES; i += 4) {
		const Floats made = LoadFloats(from + i) * gains;
		memcpy(out + i, &made, sizeof made);
		gains += step;
	}
}

// A 3D voice's two low passes (its occlusion's, on the way to the listener and to the reverb) over its 32 samples,
// bit for bit: each is state = in + (state - in) * a, the two side by side in one vector. With neither filtering, both
// outputs are the input.
inline void LowPasses(const float * from, float & directState, float & reverbState, float directA, float reverbA,
	float * direct, float * reverb) {
	if (directA == 0.0f && reverbA == 0.0f) {
		memcpy(direct, from, RAMP_SAMPLES * sizeof(float));
		memcpy(reverb, from, RAMP_SAMPLES * sizeof(float));
		directState = reverbState = from[RAMP_SAMPLES - 1];
		return;
	}
	Stereo state = { directState, reverbState };
	const Stereo a = { directA, reverbA };
	for (int i = 0; i < RAMP_SAMPLES; i++) {
		const Stereo in = { from[i], from[i] };
		state = in + (state - in) * a;
		direct[i] = state[0];
		reverb[i] = state[1];
	}
	directState = state[0];
	reverbState = state[1];
}

// spatial::Bed's stereo downmix of the six speaker channels (speakers[6][32]), bit for bit. A side gets its front
// speaker whole and, times rootHalf, its surround speaker and the centre; the fourth channel, the bass, goes nowhere.
inline void FoldBed(const float * speakers, float * left, float * right, float rootHalf) {
	const float * frontLeft = speakers, * frontRight = speakers + RAMP_SAMPLES, * centre = speakers + 2 * RAMP_SAMPLES;
	const float * rearLeft = speakers + 4 * RAMP_SAMPLES, * rearRight = speakers + 5 * RAMP_SAMPLES;
	for (int i = 0; i < RAMP_SAMPLES; i += 4) {
		const Floats middle = LoadFloats(centre + i);
		const Floats l = LoadFloats(left + i) + (LoadFloats(frontLeft + i) + (middle + LoadFloats(rearLeft + i)) * rootHalf);
		const Floats r = LoadFloats(right + i) + (LoadFloats(frontRight + i) + (middle + LoadFloats(rearRight + i)) * rootHalf);
		memcpy(left + i, &l, sizeof l);
		memcpy(right + i, &r, sizeof r);
	}
}

// Keeps `lowest` the smallest of the ring `wanted` after its entry that was `gone` became `added`: the limiter's look
// ahead without a pass over all 64 for every sample. The pass is a NEON read of memory the sample has just written from
// a VFP register, which the Cortex-A9 waits hundreds of cycles for (a Razor capture: most of the output's time).
inline void FollowLowest(float & lowest, float gone, float added, const float (&wanted)[64]) {
	if (added <= lowest)
		lowest = added;
	else if (gone == lowest)
		lowest = Lowest64(wanted);
}

// A frame of host/sound.cpp's limiter for two channels, while nothing is to be turned down: every gain the last 64
// samples want is 1 and none of the new ones wants less. The frame is then the delay line, and the gain's climb back to
// 1, the same bits as the loop's. Returns false, having changed nothing, when something is to be turned down.
// delayed is its ring of 64 samples of every output channel, wanted the ring of the gains, at where both stand.
template <class Mix, int AHEAD, int CHANNELS>
bool QuietLimiter(float * out, const Mix & mix, float (&delayed)[AHEAD][CHANNELS], const float (&wanted)[AHEAD],
	int & at, float & gain, float master, float ceiling) {
	static_assert(AHEAD == 64);   // Lowest64
	if (Lowest64(wanted) != 1.0f) return false;
	Ints over = { 0, 0, 0, 0 };
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < RAMP_SAMPLES; i += 4) {
			const Floats v = LoadFloats(&mix[c][i]) * master;
			over |= (v > ceiling) | (v < -ceiling);
		}
	if (over[0] | over[1] | over[2] | over[3]) return false;

	// back up towards 1 as the loop does (a lowest of 1 is never below the gain); it comes to rest a little under it
	float gains[RAMP_SAMPLES];
	for (float & g : gains) {
		gain += (1.0f - gain) * 0.0002f;
		g = gain;
	}
	for (int i = 0; i < RAMP_SAMPLES; i++) {
		float * row = delayed[at];
		Stereo waiting;
		memcpy(&waiting, row, sizeof waiting);
		waiting *= gains[i];
		const Stereo low = { -1.0f, -1.0f }, high = { 1.0f, 1.0f };
		waiting = waiting < low ? low : waiting;
		waiting = waiting > high ? high : waiting;
		memcpy(out + 2 * i, &waiting, sizeof waiting);
		row[0] = mix[0][i] * master;
		row[1] = mix[1][i] * master;
		at = (at + 1) % AHEAD;
	}
	return true;
}

}  // namespace jet2audio
