// The size of the resampler's kernel in Jet2's mixer (host/sound.cpp, edited by audio/sound_patches.py), and what the
// mixer keeps of its volume registers.
//
// Jet2 reads two rows of 64 weights for every output sample, out of 513 rows: 131 KB, four times the Cortex-A9's L1
// data cache, at a row that jumps with the voice's pitch. Nearly every read of a weight missed the cache, and a voice
// took 50 us of the 667 us a mix frame lasts, so a crowd of a dozen voices needed more than a core. Rows of 24 weights
// and 64 phases are 6 KB, which stay in the cache.
//
// What the long kernel was for stays true (tests/audio/test_resampler.cpp): a 22.05 kHz effect is
// flat to 7 kHz, and the images that resampling makes of it above 12 kHz are 50 dB down or more, which nobody hears. Header only.
#pragma once
#include <math.h>
#include <stdint.h>

namespace jet2audio {

constexpr int RESAMPLER_TAPS = 24;        // a kernel for a voice at or below the output's rate
constexpr int RESAMPLER_PHASES = 64;      // positions between two frames; the weights between two are interpolated
constexpr double RESAMPLER_BETA = 5.65;   // of the Kaiser window: a stopband of 60 dB
constexpr double RESAMPLER_CUTOFF = 0.91; // of the lower Nyquist, as Jet2 has it

// Half a kernel's taps for a voice played `stretch` times as fast as the output: an even count, so that the taps are
// whole vectors of four.
inline int ResamplerHalf(int taps, double stretch) {
	const int half = (int)ceil(taps / 2 * stretch);
	return half + (half & 1);
}

// The gain of a 12-bit volume register, 64ths of a decibel down, as host/sound.cpp's Attenuation computes it. The
// mixer asks for up to eight a voice in every mix frame and they seldom change, so the last few are kept. The mixer
// thread's alone.
class Attenuations {
public:
	float of(uint16_t value) {
		Entry & e = entries_[value % COUNT];
		if (e.value != value) {
			e.value = value;
			e.gain = value >= 0xFFF ? 0.0f : powf(10.0f, value / (64.0f * -20.0f));
		}
		return e.gain;
	}

private:
	static constexpr int COUNT = 64;
	struct Entry {
		int32_t value = -1;   // no register has it
		float gain = 0.0f;
	};
	Entry entries_[COUNT];
};

}  // namespace jet2audio
