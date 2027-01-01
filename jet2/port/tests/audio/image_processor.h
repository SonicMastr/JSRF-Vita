// The effects image on an engine, driven the way host/sound.cpp drives it, and the game's listeners and mix bins: shared by
// the tests of the direct path and of the reverb alone.
#pragma once
#include <math.h>
#include <string.h>

#include <initializer_list>
#include <vector>

#include <doctest.h>

#include "effects_path.h"
#include "image_run.h"
#include "mixer_math.h"

namespace audio_test {
// Internal to each test file that includes it, as reference_image.h is: these read its globals.
namespace {

// The game's two listener presets (CTrtSoundXbox::SwitchReverb, and SoundBankPlay.cpp at each bank load): I3DL2
// NOREVERB, and SEWERPIPE in the sewer stages.
inline const reference::I3dl2Listener NO_REVERB = { -10000, -10000, 0.0f, 1.0f, 1.0f, -10000, 0.0f, -10000, 0.0f, 0.0f, 0.0f, 5000.0f };
inline const reference::I3dl2Listener SEWER = { -1000, -1000, 0.0f, 2.81f, 0.14f, 429, 0.014f, 648, 0.021f, 80.0f, 60.0f, 5000.0f };

constexpr float LSB = 2.0f / 8388608.0f;

// The mix bins of one frame as floats, on the bins given only: noise at several levels (past full scale too), tones,
// steps and silence, changing every few frames.
class Mix {
public:
	void Fill(uint32_t frame, std::initializer_list<int> heard, float * bins) {
		memset(bins, 0, 32 * 32 * sizeof(float));
		if (frame % 53 == 0)
			for (int b = 0; b < 32; b++) kind_[b] = random_.below(5);
		for (int b : heard) {
			for (uint32_t i = 0; i < 32; i++) {
				float & v = bins[b * 32 + i];
				float noise = (float)((int32_t)random_.next() >> 8) / 8388608.0f;
				switch (kind_[b]) {
				case 0: v = 0.0f; break;
				case 1: v = noise * 3.0f; break;                  // past the processor's full scale
				case 2: v = 0.4f * sinf((float)(frame * 32 + i) * 0.011f * (float)(b + 1)); break;
				case 3: v = noise / 1000.0f; break;               // quiet
				case 4: v = (i / 8) % 2 ? 0.9f : -0.9f; break;
				}
			}
		}
	}

private:
	Random random_{ 17 };
	uint32_t kind_[32] = {};
};

// The image on an engine, with the listener set the way the game sets it.
struct Processor {
	jet2audio::GpEngine engine;
	std::vector<float> speakers = std::vector<float>(6 * 32);

	Processor() { CopyProcessor(*reference::s_gp, engine); }
	// The interpreter does the host's calculation (it keeps the image's effect tables), and the engine gets what the host's
	// SetEffectData, CommitEffectChanges and ServiceStateLoad give a processor: the reverb's state from its flags to the
	// end of the parameters. The host reads the flags from the running processor, so its "set up" bit stays.
	void Listener(const reference::I3dl2Listener & listener) {
		REQUIRE(reference::SetReverb(listener));
		reference::ServiceStateLoad();
		const reference::EffectMap & reverb = reference::s_effects[0];
		const uint32_t flags = offsetof(reference::ReverbParams, flags) / 4;
		uint32_t live = engine.ReadX(reverb.stateWord + flags) & 1;
		for (uint32_t i = flags; i < sizeof(reference::ReverbParams) / 4; i++)
			engine.WriteX(reverb.stateWord + i, reference::s_gp->ReadX(reverb.stateWord + i) | (i == flags ? live : 0));
		memcpy(&engine.scratch[reverb.scratchState], &reference::s_gp->scratch[reverb.scratchState], sizeof(reference::ReverbParams));
	}
	void Run(const float * bins) {
		jet2audio::To24Scaled(bins, 0.5f, engine.x + MIX_BINS, 32 * 32);
		engine.interrupts &= ~0x80u;
		REQUIRE(engine.Call(PROCESS_ENTRY, FRAME_BUDGET));
		for (int i = 0; i < 6 * 32; i++) speakers[i] = (float)((int32_t)(engine.x[MIX_BINS + i] << 8) >> 8) * LSB;
	}
};

inline uint32_t GainsWord() {
	return reference::s_effects[0].stateWord + offsetof(reference::ReverbParams, reflectionsOutputGain) / 4;
}

inline bool Load() {
	std::vector<uint8_t> image = ReadImage();
	if (image.empty()) {
		MESSAGE("SKIPPED: set JSRF_DISC to the extracted disc to compare on the real effects image");
		return false;
	}
	REQUIRE(reference::LoadImage(image));
	return true;
}

// The first sample where two frames of speakers differ by more than `steps` of 24 bits, or -1.
inline int Difference(const std::vector<float> & a, const std::vector<float> & b, float steps) {
	for (int i = 0; i < 6 * 32; i++)
		if (fabsf(a[i] - b[i]) > steps * LSB) return i;
	return -1;
}

}  // namespace
}  // namespace audio_test
