// Only for the Vita compile check: the header-only mixer loops as NEON code.
#include "mixer_math.h"

float UseMixerMath(const float * ring, const float * weights, uint32_t * words) {
	float both[2];
	jet2audio::SincDot2(ring, ring, 511, 3, weights, weights, 0.5f, 64, both);
	jet2audio::To24Scaled(ring, 0.5f, words, 1024);
	return both[0] + jet2audio::SincDot(ring, 511, 3, weights, weights, 0.5f, 64) + jet2audio::Lowest64(weights);
}
