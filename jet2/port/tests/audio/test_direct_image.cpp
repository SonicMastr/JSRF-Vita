// The direct path against the effects engine on the user's effects image (JSRF_DISC; skipped without it): with the
// reverb off the engine's six speaker bins must be exactly what the direct path computes, and the choice between the two
// (effects_path.h) must give the same sound across the reverb going on and off. The engine itself is checked against the
// interpreter in test_image.cpp.
#include <math.h>
#include <string.h>

#include <vector>

#include <doctest.h>

#include "effects_path.h"
#include "image_processor.h"

using jet2audio::EffectsMode;
using jet2audio::EffectsPath;
using jet2audio::GpEngine;
using namespace audio_test;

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
		if (path.Shortcut(bins.data(), speakers.data(), processor.engine, GainsWord(), reference::SCRATCH_DELAYS, room)) return true;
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
	CHECK(back <= EffectsPath::QUIET_FRAMES + 300);  // the stages after the reverb ring out first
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
		if (!path.Shortcut(bins.data(), speakers.data(), processor.engine, GainsWord(), reference::SCRATCH_DELAYS, room)) {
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
