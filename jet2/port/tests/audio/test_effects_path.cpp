// The choice between the direct path and the effects engine, and the direct path's arithmetic (effects_path.h). No
// effects image needed: the engine here only holds memory. The equivalence with the image is test_direct_image.cpp.
#include <math.h>
#include <string.h>

#include <string>
#include <vector>

#include <doctest.h>

#include "effects_path.h"
#include "gp_engine.h"

using jet2audio::EffectsMode;
using jet2audio::EffectsPath;
using jet2audio::GpEngine;

namespace {

constexpr uint32_t GAINS = 0x200;        // where the tests put the reverb's six output gains in X memory
constexpr uint32_t DELAYS = 0x100;       // where the tests' delay lines begin in scratch memory
constexpr float LSB = 2.0f / 8388608.0f;  // one step of the engine's 24-bit words, as a speaker sample

struct Fixture {
	std::vector<float> bins = std::vector<float>(32 * 32);
	std::vector<float> speakers = std::vector<float>(6 * 32);
	GpEngine gp;
	EffectsPath path;

	explicit Fixture(EffectsMode mode = EffectsMode::Auto) : path(mode) {
		gp.scratch.assign(0x200, 0xAA);
		path.ImageLoaded();
	}
	void Sound(int bin, float value = 0.25f) { bins[bin * 32 + 5] = value; }
	void Silence() { std::fill(bins.begin(), bins.end(), 0.0f); }
	void ReverbGain(uint32_t value) { gp.WriteX(GAINS + 4, value); }
	bool Direct(int room = -10000) { return path.Shortcut(bins.data(), speakers.data(), gp, GAINS, DELAYS, room); }
	// the engine's frame says the same as the direct path, or differs in one sample
	void EngineRan(bool same) {
		std::vector<float> engine(6 * 32);
		jet2audio::DirectSpeakers(bins.data(), engine.data());
		if (!same) engine[77] += 100 * LSB;
		path.EngineRan(bins.data(), engine.data());
	}
};

}  // namespace

TEST_CASE("the direct path passes the six speaker bins and feeds the fronts to the rears") {
	std::vector<float> bins(32 * 32), speakers(6 * 32, 9.0f);
	for (int bin = 0; bin < 6; bin++) bins[bin * 32] = 0.125f * (float)(bin + 1);
	bins[0 * 32 + 1] = 5.0f;    // beyond the processor's full scale
	bins[1 * 32 + 1] = -5.0f;
	bins[10 * 32] = 1.0f;       // the reverb's send: nothing of it with the reverb off
	jet2audio::DirectSpeakers(bins.data(), speakers.data());
	for (int bin = 0; bin < 4; bin++) CHECK(speakers[bin * 32] == 0.125f * (float)(bin + 1));
	// the front, as 24 bits, times 4194000 / 2^23 rounded down
	const int32_t left = (int32_t)(0.125f * 0.5f * 8388608.0f), rearLeft = (int32_t)(0.625f * 0.5f * 8388608.0f);
	CHECK(speakers[4 * 32] == (float)(rearLeft + (int32_t)(((int64_t)left * 4194000) >> 23)) * LSB);
	CHECK(speakers[0 * 32 + 1] == 8388607.0f * LSB);
	CHECK(speakers[1 * 32 + 1] == -8388608.0f * LSB);
	CHECK(speakers[4 * 32 + 1] == (float)(int32_t)(((int64_t)8388607 * 4194000) >> 23) * LSB);
	CHECK(speakers[5 * 32 + 1] == (float)(int32_t)(((int64_t)-8388608 * 4194000) >> 23) * LSB);
	CHECK(speakers[2 * 32 + 1] == 0.0f);
}

TEST_CASE("speaker bins alone run direct, whatever the reverb does") {
	Fixture f;
	for (int bin = 0; bin < 6; bin++) f.Sound(bin);
	CHECK(f.Direct());
	f.ReverbGain(1234);
	CHECK(f.Direct(-1000));
	CHECK(f.path.Message() == nullptr);
}

TEST_CASE("a send to the reverb matters only while the reverb is on") {
	Fixture f;
	f.Sound(10);
	CHECK(f.Direct());
	f.ReverbGain(1234);
	CHECK_FALSE(f.Direct(-1000));
	const char * line = f.path.Message();
	REQUIRE(line);
	CHECK(std::string(line).find("SetI3DL2Listener") != std::string::npos);
	CHECK(std::string(line).find("-1000") != std::string::npos);
	f.EngineRan(false);
	CHECK_FALSE(f.Direct(-1000));
	CHECK(f.path.Message() == nullptr);  // once
}

TEST_CASE("sound on a bin outside the speakers and the reverb's send takes the engine") {
	for (int bin : { 6, 9, 11, 12, 31 }) {
		Fixture f;
		f.Sound(bin);
		CHECK_FALSE(f.Direct());
		const char * line = f.path.Message();
		REQUIRE(line);
		CHECK(std::string(line).find("mix bin " + std::to_string(bin)) != std::string::npos);
	}
}

TEST_CASE("a value the processor's 24 bits round to nothing is silence") {
	Fixture f;
	f.ReverbGain(1);
	f.Sound(12, 1.0f / 8388608.0f);  // half a step once scaled: rounds to even, 0
	f.Sound(10, -1.0f / 8388608.0f);
	CHECK(f.Direct());
	f.Sound(12, 1.5f / 8388608.0f);
	CHECK_FALSE(f.Direct());
}

TEST_CASE("back to direct once the engine has said the same as it for half a second") {
	Fixture f;
	f.Sound(12);
	CHECK_FALSE(f.Direct());
	f.EngineRan(true);       // the send still sounds: does not count
	f.Silence();
	f.Sound(0);
	for (int i = 0; i < EffectsPath::QUIET_FRAMES - 1; i++) {
		REQUIRE_FALSE(f.Direct());
		f.EngineRan(true);
	}
	REQUIRE_FALSE(f.Direct());
	f.EngineRan(false);      // a tail still sounds: the count starts again
	for (int i = 0; i < EffectsPath::QUIET_FRAMES; i++) {
		REQUIRE_FALSE(f.Direct());
		f.EngineRan(true);
	}
	CHECK(f.Direct());
}

TEST_CASE("the delay lines are cleared when the engine takes over again, and not otherwise") {
	Fixture f;
	f.Sound(0);
	CHECK(f.Direct());
	CHECK(f.gp.scratch[DELAYS] == 0xAA);
	f.Silence();
	f.Sound(12);
	CHECK_FALSE(f.Direct());
	for (size_t i = 0; i < f.gp.scratch.size(); i++) REQUIRE(f.gp.scratch[i] == (i < DELAYS ? 0xAA : 0));
	f.gp.scratch[DELAYS + 1] = 7;  // the engine's own writes stay while it runs
	f.EngineRan(false);
	CHECK_FALSE(f.Direct());
	CHECK(f.gp.scratch[DELAYS + 1] == 7);
}

TEST_CASE("after the game writes an effect's parameters only the engine is right") {
	Fixture f;
	f.Sound(0);
	f.path.EffectDataWritten();
	CHECK_FALSE(f.Direct());
	const char * line = f.path.Message();
	REQUIRE(line);
	CHECK(std::string(line).find("SetEffectData") != std::string::npos);
	for (int i = 0; i < 2 * EffectsPath::QUIET_FRAMES; i++) {
		f.EngineRan(true);
		REQUIRE_FALSE(f.Direct());
	}
	f.path.ImageLoaded();  // a new image: its own parameters again
	CHECK(f.Direct());
}

TEST_CASE("the forced modes ignore the guard") {
	Fixture engine(EffectsMode::Engine);
	engine.Sound(0);
	CHECK_FALSE(engine.Direct());
	Fixture direct(EffectsMode::Direct);
	direct.ReverbGain(1);
	direct.Sound(10);
	direct.Sound(12);
	direct.path.EffectDataWritten();
	CHECK(direct.Direct(-1000));
}

// ---- the sound runs short (EffectsPath::Queued) ----

TEST_CASE("with little sound queued the effects give way for a while, then come back from silence") {
	Fixture f;
	f.Sound(12);
	f.path.Queued(EffectsPath::ENOUGH_BLOCKS);
	CHECK_FALSE(f.Direct());      // enough: the whole program
	CHECK(f.path.Message());
	f.EngineRan(false);
	f.gp.scratch[DELAYS + 1] = 7;   // an echo
	f.path.Queued(EffectsPath::ENOUGH_BLOCKS - 1);
	REQUIRE(f.Direct());
	const char * line = f.path.Message();
	REQUIRE(line);
	CHECK(std::string(line).find("no effects for 1 s") != std::string::npos);
	f.path.Queued(6);               // a full queue again does not end it
	for (int i = 1; i < EffectsPath::DRY_FRAMES; i++) REQUIRE(f.Direct());
	CHECK(f.path.DryFrames() == EffectsPath::DRY_FRAMES);
	CHECK(f.path.Message() == nullptr);
	CHECK_FALSE(f.Direct());
	CHECK(f.gp.scratch[DELAYS + 1] == 0);   // the echo is from before
	CHECK(f.gp.scratch[DELAYS - 1] == 0xAA);
}

TEST_CASE("the direct path alone has nothing to give way") {
	Fixture f;
	f.Sound(0);
	f.path.Queued(0);
	CHECK(f.Direct());
	CHECK(f.path.DryFrames() == 0);
	CHECK(f.path.Message() == nullptr);
	f.path.Queued(6);
	f.Sound(12);
	CHECK_FALSE(f.Direct());   // and nothing is held against it
}

TEST_CASE("effects that leave too little sound again soon stay off twice as long, up to a limit") {
	Fixture f;
	f.Sound(12);
	auto dryFrames = [&](int wetBefore) {
		f.path.Queued(6);
		for (int i = 0; i < wetBefore; i++) REQUIRE_FALSE(f.Direct());
		f.path.Queued(0);
		const uint64_t before = f.path.DryFrames();
		REQUIRE(f.Direct());
		f.path.Queued(6);
		while (f.Direct()) {}
		return (int)(f.path.DryFrames() - before);
	};
	for (int expected = EffectsPath::DRY_FRAMES; expected < EffectsPath::DRY_LIMIT; expected *= 2) CHECK(dryFrames(10) == expected);
	CHECK(dryFrames(10) == EffectsPath::DRY_LIMIT);
	CHECK(dryFrames(10) == EffectsPath::DRY_LIMIT);
	CHECK(dryFrames(EffectsPath::WELL_FRAMES) == EffectsPath::DRY_FRAMES);   // it went well for a while
}

TEST_CASE("--sound-effects engine never gives way") {
	Fixture f(EffectsMode::Engine);
	f.Sound(12);
	f.path.Queued(0);
	CHECK_FALSE(f.Direct());
	CHECK(f.path.DryFrames() == 0);
}

TEST_CASE("the direct frames are counted") {
	Fixture f;
	f.Direct();
	f.Direct();
	CHECK(f.path.DirectFrames() == 2);
}

namespace {

// Mix samples of every kind: ordinary ones, those that fall half way between two 24-bit words, full scale and past it,
// both zeros and values that round to nothing.
float Sample(uint32_t & seed) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	const int32_t word = static_cast<int32_t>(seed % 0x1000000) - 0x800000;
	switch (seed >> 24 & 7) {
	case 0: return (word + 0.5f) * (2.0f / 8388608.0f);   // a tie once halved
	case 1: return (word % 8 + 0.5f) * (2.0f / 8388608.0f);
	case 2: return (seed & 1) ? 3.0f : -3.0f;
	case 3: return (seed & 1) ? 0.0f : -0.0f;
	case 4: return (seed & 1) ? 2.0f - 2.0f / 8388608.0f : -2.0f;
	case 5: return static_cast<float>(word) * 1e-13f;
	default: return static_cast<float>(word) * (2.3f / 8388608.0f);
	}
}

}  // namespace

TEST_CASE("the direct path in registers gives the same bits") {
	uint32_t seed = 12345;
	std::vector<float> bins(32 * 32), one(6 * 32), other(6 * 32);
	for (int frame = 0; frame < 20000; frame++) {
		for (float & v : bins) v = Sample(seed);
		jet2audio::DirectSpeakers(bins.data(), one.data());
		jet2audio::DirectSpeakersInRegisters(bins.data(), other.data());
		REQUIRE(memcmp(one.data(), other.data(), one.size() * sizeof(float)) == 0);
	}
}

TEST_CASE("bins known to hold nothing need no look, and the choice stays the same") {
	uint32_t seed = 99;
	for (int frame = 0; frame < 3000; frame++) {
		Fixture plain, marked;
		plain.ReverbGain(frame % 3 == 0);
		marked.ReverbGain(frame % 3 == 0);
		uint32_t written = 0;
		for (int sound = frame % 4; sound > 0; sound--) {
			const int bin = static_cast<int>(Sample(seed) > 0 ? seed % 32 : seed % 6);
			const float value = seed >> 8 & 1 ? 0.25f : 1.0f / 8388608.0f;
			plain.Sound(bin, value);
			marked.Sound(bin, value);
			written |= 1u << bin;
		}
		if (frame % 5 == 0) written |= seed;   // a bin marked and still empty
		const bool direct = plain.Direct();
		REQUIRE(marked.path.Shortcut(marked.bins.data(), marked.speakers.data(), marked.gp, GAINS, DELAYS, -10000, written) == direct);
		if (direct) REQUIRE(memcmp(plain.speakers.data(), marked.speakers.data(), 6 * 32 * sizeof(float)) == 0);
	}
}
