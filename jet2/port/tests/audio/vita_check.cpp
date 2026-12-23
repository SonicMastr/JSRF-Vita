// Only for the Vita compile check: the header-only mixer loops as NEON code, and what a voice keeps.
#include "mixer_math.h"
#include "voice_cache.h"

double UseVoiceCache(const uint8_t * data, uint32_t bytes, long long block, long pitch_register) {
	jet2audio::DecodedFrom from;
	from.remember(data, 2);
	jet2audio::PitchStep step;
	return from.still(data, bytes, block, 2) ? step.of(pitch_register) : 0.0;
}

float UseMixerMath(const float * ring, const float * weights, uint32_t * words) {
	float both[2];
	jet2audio::SincDot2(ring, ring, 511, 3, weights, weights, 0.5f, 64, both);
	jet2audio::To24Scaled(ring, 0.5f, words, 1024);
	return both[0] + jet2audio::SincDot(ring, 511, 3, weights, weights, 0.5f, 64) + jet2audio::Lowest64(weights);
}
