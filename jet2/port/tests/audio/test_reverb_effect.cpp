// The reverb as native code (reverb_effect.h) against its instructions on the engine, on the user's image (JSRF_DISC;
// skipped without it): from random gains, filters, delay lines and input, and frame after frame with the game's listener.
#include <string.h>

#include <memory>
#include <vector>

#include <doctest.h>

#include "gp_kernels.h"
#include "image_processor.h"
#include "reverb_effect.h"

using jet2audio::GpEngine;
using namespace audio_test;

namespace {

constexpr uint32_t STATE_WORDS = 554;                    // of the reverb
constexpr uint32_t FLAGS = 4, FORM = 105;
constexpr uint32_t STEADY_AFTER = 400;                   // frames from new parameters on
// The words that hold gains and the filters' contents, which the code only calculates with.
constexpr struct { uint32_t first, last; } VALUES[] = { { 89, 98 }, { 106, 146 }, { 504, 509 } };

struct Effect {
	uint32_t code, end, state;
	Effect() {
		const auto & maps = reference::s_imageDesc.maps;
		code = (uint32_t)((const uint32_t *)maps[0].codeSegment - reference::s_gp->p);
		end = (uint32_t)((const uint32_t *)maps[1].codeSegment - reference::s_gp->p);
		state = reference::s_effects[0].stateWord;
	}
	void OnEngine(GpEngine & gp) const {
		gp.interrupts &= ~0x80u;
		REQUIRE(gp.CallRange(code, end, FRAME_BUDGET));
	}
};

// What outlasts a frame or is heard of it: the state, the delay lines, every bin but the send's.
void Same(const GpEngine & engine, const GpEngine & native, const Effect & effect, int trial) {
	CAPTURE(trial);
	for (uint32_t i = 0; i < STATE_WORDS; i++)
		if (engine.x[effect.state + i] != native.x[effect.state + i])
			FAIL("state word " << i << ": " << engine.x[effect.state + i] << " natively " << native.x[effect.state + i]);
	for (uint32_t i = 0; i < BINS * BIN_SAMPLES; i++)
		if (i / BIN_SAMPLES != 10 && engine.x[MIX_BINS + i] != native.x[MIX_BINS + i])
			FAIL("bin " << i / BIN_SAMPLES << " sample " << i % BIN_SAMPLES << ": " << engine.x[MIX_BINS + i] << " natively "
				<< native.x[MIX_BINS + i]);
	REQUIRE(engine.scratch == native.scratch);
	REQUIRE(engine.dma.next == native.dma.next);
	REQUIRE(engine.dma.control == native.dma.control);
	REQUIRE(engine.interrupts == native.interrupts);
}

// Two processors in the same steady state of the sewers' reverb.
struct Two {
	Processor engine, native;
	Mix mix;
	std::vector<float> bins = std::vector<float>(BINS * BIN_SAMPLES);
	uint32_t frame = 0;

	void Listener(const reference::I3dl2Listener & listener) {
		engine.Listener(listener);
		native.Listener(listener);
	}
	void Fill() {
		mix.Fill(frame++, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }, bins.data());
		jet2audio::To24Scaled(bins.data(), 0.5f, engine.engine.x + MIX_BINS, BINS * BIN_SAMPLES);
		memcpy(native.engine.x + MIX_BINS, engine.engine.x + MIX_BINS, BINS * BIN_SAMPLES * 4);
	}
};

}  // namespace

TEST_CASE("the reverb's code on the user's image is the known one, and only that is") {
	if (!Load()) return;
	const Effect effect;
	std::unique_ptr<Processor> p(new Processor);
	p->Listener(SEWER);
	GpEngine & gp = p->engine;
	const uint32_t words = effect.end - effect.code;
	CHECK_FALSE(jet2audio::ReverbEffectKnown(gp, effect.code, words, effect.state));   // its first frame lays out the state
	p->Run(std::vector<float>(BINS * BIN_SAMPLES).data());
	CAPTURE(jet2audio::BodyHash(gp.p + effect.code, words));
	CHECK(jet2audio::ReverbEffectKnown(gp, effect.code, words, effect.state));
	CHECK_FALSE(jet2audio::ReverbEffectKnown(gp, effect.code, words - 1, effect.state));
	CHECK_FALSE(jet2audio::ReverbEffectKnown(gp, effect.code, GpEngine::PSIZE, effect.state));
	gp.p[effect.code + 500] ^= 1;
	CHECK_FALSE(jet2audio::ReverbEffectKnown(gp, effect.code, words, effect.state));
	gp.p[effect.code + 500] ^= 1;
	// a block of samples somewhere else
	gp.x[effect.state + 11 + 7] += 16;
	CHECK_FALSE(jet2audio::ReverbEffectKnown(gp, effect.code, words, effect.state));
}

TEST_CASE("the reverb natively from random values: every result is the instructions'") {
	if (!Load()) return;
	const Effect effect;
	std::unique_ptr<Two> two(new Two);
	two->Listener(SEWER);
	for (uint32_t n = 0; n < STEADY_AFTER; n++) {
		two->Fill();
		effect.OnEngine(two->engine.engine);
	}
	GpEngine & engine = two->engine.engine, & native = two->native.engine;
	REQUIRE(jet2audio::ReverbEffectRuns(engine, effect.state));
	Random random(77);
	for (int trial = 0; trial < 1500; trial++) {
		for (const auto & range : VALUES)
			for (uint32_t i = range.first; i <= range.last; i++) engine.x[effect.state + i] = random.word();
		if (trial % 10 == 0)
			for (size_t i = 0; i + 4 <= engine.scratch.size(); i += 4) {
				const uint32_t word = random.word();
				memcpy(&engine.scratch[i], &word, 4);
			}
		for (uint32_t i = 0; i < BINS * BIN_SAMPLES; i++) engine.x[MIX_BINS + i] = random.word();
		memcpy(native.x, engine.x, sizeof engine.x);
		native.scratch = engine.scratch;
		native.dma = engine.dma;
		effect.OnEngine(engine);
		REQUIRE(RunReverbEffect(native, effect.code, effect.state));
		Same(engine, native, effect, trial);
	}
}

TEST_CASE("the reverb natively for a minute: nothing drifts from the instructions, whenever the listener changes") {
	if (!Load()) return;
	const Effect effect;
	std::unique_ptr<Two> two(new Two);
	GpEngine & engine = two->engine.engine, & native = two->native.engine;
	Random random(5);
	// A change takes some 330 frames to come to its values: most come before the last one has, some long after.
	int natively = 0, change = 0, changes = 0;
	for (int n = 0; n < 40000; n++) {
		if (n == change) {
			two->Listener(changes % 2 ? Preset((uint32_t)changes) : SEWER);
			change += changes % 4 == 3 ? 3000 : 1 + (int)random.below(500);
			changes++;
		}
		two->Fill();
		effect.OnEngine(engine);
		if (jet2audio::ReverbEffectRuns(native, effect.state)) {
			REQUIRE(RunReverbEffect(native, effect.code, effect.state));
			natively++;
		} else {
			effect.OnEngine(native);
		}
		Same(engine, native, effect, n);
	}
	CHECK(changes > 40);
	CHECK(natively == 40000 - 1);   // all but the first, which sets the effect up
}

TEST_CASE("the reverb does not run natively before its first frame, nor in another form or arithmetic") {
	if (!Load()) return;
	const Effect effect;
	std::unique_ptr<Two> two(new Two);
	two->Listener(SEWER);
	GpEngine & gp = two->engine.engine;
	uint32_t * const state = gp.x + effect.state;
	REQUIRE(state[FORM] == 4);
	CHECK_FALSE(jet2audio::ReverbEffectRuns(gp, effect.state));
	two->Fill();
	effect.OnEngine(gp);
	REQUIRE((state[FLAGS] & 1) == 1);
	CHECK(jet2audio::ReverbEffectRuns(gp, effect.state));
	state[FORM] = 3;
	CHECK_FALSE(jet2audio::ReverbEffectRuns(gp, effect.state));
	state[FORM] = 4;
	gp.reg.r[jet2audio::REG_CODE_SR] |= jet2audio::SR_SM;
	CHECK_FALSE(jet2audio::ReverbEffectRuns(gp, effect.state));
}
