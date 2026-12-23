// The direct path against the effects engine on the user's effects image (JSRF_DISC; skipped without it): with the
// reverb off the engine's six speaker bins must be exactly what the direct path computes, and the choice between the two
// (effects_path.h) must give the same sound across the reverb going on and off. The engine itself is checked against the
// interpreter in test_image.cpp.
#include <math.h>
#include <string.h>

#include <vector>

#include <doctest.h>

#include "effects_path.h"
#include "image_run.h"
#include "mixer_math.h"

using jet2audio::EffectsMode;
using jet2audio::EffectsPath;
using jet2audio::GpEngine;
using namespace audio_test;

namespace {

// The game's two listener presets (CTrtSoundXbox::SwitchReverb, and SoundBankPlay.cpp at each bank load): I3DL2
// NOREVERB, and SEWERPIPE in the sewer stages.
const reference::I3dl2Listener NO_REVERB = { -10000, -10000, 0.0f, 1.0f, 1.0f, -10000, 0.0f, -10000, 0.0f, 0.0f, 0.0f, 5000.0f };
const reference::I3dl2Listener SEWER = { -1000, -1000, 0.0f, 2.81f, 0.14f, 429, 0.014f, 648, 0.021f, 80.0f, 60.0f, 5000.0f };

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
	GpEngine engine;
	std::vector<float> speakers = std::vector<float>(6 * 32);

	Processor() { CopyProcessor(*reference::s_gp, engine); }
	// The interpreter does the host's writing (it keeps the image's effect tables), and the engine gets what the host's
	// SetEffectData and ServiceStateLoad give a processor: the reverb's state from its flags to its end.
	void Listener(const reference::I3dl2Listener & listener) {
		REQUIRE(reference::SetReverb(listener));
		reference::ServiceStateLoad();
		const reference::EffectMap & reverb = reference::s_effects[0];
		for (uint32_t i = offsetof(reference::ReverbParams, flags) / 4; i < sizeof(reference::ReverbParams) / 4; i++)
			engine.WriteX(reverb.stateWord + i, reference::s_gp->ReadX(reverb.stateWord + i));
		memcpy(&engine.scratch[reverb.scratchState], &reference::s_gp->scratch[reverb.scratchState], sizeof(reference::ReverbParams));
	}
	void Run(const float * bins) {
		jet2audio::To24Scaled(bins, 0.5f, engine.x + MIX_BINS, 32 * 32);
		engine.interrupts &= ~0x80u;
		REQUIRE(engine.Call(PROCESS_ENTRY, FRAME_BUDGET));
		for (int i = 0; i < 6 * 32; i++) speakers[i] = (float)((int32_t)(engine.x[MIX_BINS + i] << 8) >> 8) * LSB;
	}
};

uint32_t GainsWord() {
	return reference::s_effects[0].stateWord + offsetof(reference::ReverbParams, reflectionsOutputGain) / 4;
}

bool Load() {
	std::vector<uint8_t> image = ReadImage();
	if (image.empty()) {
		MESSAGE("SKIPPED: set JSRF_DISC to the extracted disc to compare on the real effects image");
		return false;
	}
	REQUIRE(reference::LoadImage(image));
	return true;
}

// The first sample where two frames of speakers differ by more than `steps` of 24 bits, or -1.
int Difference(const std::vector<float> & a, const std::vector<float> & b, float steps) {
	for (int i = 0; i < 6 * 32; i++)
		if (fabsf(a[i] - b[i]) > steps * LSB) return i;
	return -1;
}

}  // namespace

TEST_CASE("with the reverb off the engine's speakers are the direct path's, bit for bit") {
	if (!Load()) return;
	// the sewer's delays, decay and filters with the room shut: its output gains are all 0 (the sewer's own reflections
	// and reverb levels would lift the late reverb's to 1 of 65536, which the guard takes for on)
	reference::I3dl2Listener loudButSilent = SEWER;
	loudButSilent.room = -10000;
	loudButSilent.reflections = loudButSilent.reverb = 0;
	for (const reference::I3dl2Listener & listener : { NO_REVERB, loudButSilent }) {
		Processor processor;
		processor.Listener(listener);
		Mix mix;
		std::vector<float> bins(32 * 32), direct(6 * 32);
		for (int frame = 0; frame < 6000; frame++) {
			mix.Fill((uint32_t)frame, { 0, 1, 2, 3, 4, 5, 10 }, bins.data());
			processor.Run(bins.data());
			jet2audio::DirectSpeakers(bins.data(), direct.data());
			int at = Difference(processor.speakers, direct, 0);
			if (at >= 0)
				FAIL("frame " << frame << ": speaker " << at / 32 << " sample " << at % 32 << " engine " << processor.speakers[at]
					<< " direct " << direct[at]);
		}
	}
}

TEST_CASE("the image as it comes, its reverb on, passes the speaker bins the same while nothing sends to the reverb") {
	if (!Load()) return;
	Processor processor;
	Mix mix;
	std::vector<float> bins(32 * 32), direct(6 * 32);
	for (int frame = 0; frame < 3000; frame++) {
		mix.Fill((uint32_t)frame, { 0, 1, 2, 3, 4, 5 }, bins.data());
		processor.Run(bins.data());
		jet2audio::DirectSpeakers(bins.data(), direct.data());
		REQUIRE(Difference(processor.speakers, direct, 0) == -1);
	}
}

TEST_CASE("the sewer's reverb takes the engine, leaving it gives the direct path back, and nothing stale returns") {
	if (!Load()) return;
	Processor processor;
	EffectsPath path(EffectsMode::Auto);
	path.ImageLoaded();
	Mix mix;
	std::vector<float> bins(32 * 32), speakers(6 * 32), direct(6 * 32);
	int engineFrames = 0, room = -10000;
	auto frame = [&](int n, std::initializer_list<int> heard) {
		mix.Fill((uint32_t)n, heard, bins.data());
		jet2audio::DirectSpeakers(bins.data(), direct.data());
		if (path.Direct(bins.data(), speakers.data(), processor.engine, GainsWord(), reference::SCRATCH_DELAYS, room)) return true;
		processor.Run(bins.data());
		path.EngineRan(bins.data(), processor.speakers.data());
		speakers = processor.speakers;
		engineFrames++;
		return false;
	};
	auto listener = [&](const reference::I3dl2Listener & l) {
		processor.Listener(l);
		room = l.room;
	};

	listener(NO_REVERB);
	for (int n = 0; n < 200; n++) REQUIRE(frame(n, { 0, 1, 10 }));

	listener(SEWER);
	bool wet = false;
	for (int n = 0; n < 1500; n++) {
		frame(n, { 0, 1, 10 });
		if (n > 600 && Difference(speakers, direct, 100) >= 0) wet = true;
	}
	CHECK(wet);  // the reverb is heard, so the engine was needed

	listener(NO_REVERB);
	int before = engineFrames, back = -1;
	for (int n = 0; n < 4000 && back < 0; n++)
		if (frame(n, { 0, 1, 10 })) back = n;
	MESSAGE("direct again " << back << " frames after the reverb went off (" << engineFrames - before << " on the engine)");
	REQUIRE(back >= 0);
	CHECK(back <= EffectsPath::QUIET_FRAMES + 16);
	for (int n = 0; n < 1500; n++) {
		REQUIRE(frame(n, { 0, 1, 10 }));   // sends go on, unheard
		REQUIRE(Difference(speakers, direct, 0) == -1);
	}

	// into the sewer again after silence: what was in the reverb's lines from the first visit must not come back
	listener(SEWER);
	for (int n = 0; n < 1000; n++) frame(n, {});
	CHECK(path.DirectFrames() >= 1000);
	bins.assign(32 * 32, 0.0f);
	bins[10 * 32] = 1.0f / 4194304.0f;   // the smallest send: the engine takes over, and should be all but silent
	int loud = 0;
	for (int n = 0; n < 1500; n++) {
		if (!path.Direct(bins.data(), speakers.data(), processor.engine, GainsWord(), reference::SCRATCH_DELAYS, room)) {
			processor.Run(bins.data());
			path.EngineRan(bins.data(), processor.speakers.data());
			speakers = processor.speakers;
		}
		bins[10 * 32] = 0.0f;
		for (float v : speakers)
			if (fabsf(v) > 16 * LSB) loud++;
	}
	CHECK(loud == 0);
}
