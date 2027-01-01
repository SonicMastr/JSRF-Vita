// The reverb alone (reverb_stages.h: effect 0 on the engine or natively, the stages after it, the direct matrix) against
// the whole effects program on the user's image (JSRF_DISC; skipped without it), and the path's choice between them
// across the game entering and leaving its sewer stages.
#include <math.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <vector>

#include <doctest.h>

#include "effects_path.h"
#include "image_processor.h"
#include "reverb_stages.h"

using jet2audio::EffectsMode;
using jet2audio::EffectsPath;
using jet2audio::GpEngine;
using jet2audio::ReverbChain;
using namespace audio_test;

namespace {

// The image's effects 0 to 9, as host/sound.cpp's DownloadImage lays them out (audio/sound_patches.py passes the same).
ReverbChain Chain() {
	ReverbChain chain;
	for (int i = 0; i < ReverbChain::EFFECTS; i++) {
		const auto & map = reference::s_imageDesc.maps[i];
		chain.effects[i] = { (uint32_t)((const uint32_t *)map.codeSegment - reference::s_gp->p), (uint32_t)(map.codeSize / 4),
			reference::s_effects[i].stateWord };
	}
	return chain;
}

// The speaker bins and the reverb's send, the send only while `sends`.
void Fill(Mix & mix, uint32_t frame, bool sends, float * bins) {
	if (sends) mix.Fill(frame, { 0, 1, 2, 3, 4, 5, 10 }, bins);
	else mix.Fill(frame, { 0, 1, 2, 3, 4, 5 }, bins);
}

}  // namespace

TEST_CASE("the chain of the user's image is the one the stages were written for") {
	if (!Load()) return;
	ReverbChain chain = Chain();
	CHECK(jet2audio::ChainUsable(chain, GainsWord()));
	CHECK_FALSE(jet2audio::ChainUsable(chain, 0));
	ReverbChain other = chain;
	other.effects[3].codeWords++;
	CHECK_FALSE(jet2audio::ChainUsable(other, GainsWord()));
	CHECK_FALSE(jet2audio::ChainUsable(ReverbChain(), GainsWord()));
}

TEST_CASE("effect 0 with the stages natively is the whole effects program, bit for bit") {
	if (!Load()) return;
	bool known = false;
	SUBCASE("effect 0 on the engine") {}
	SUBCASE("effect 0 natively") { known = true; }
	Processor full, alone;
	full.Listener(SEWER);
	alone.Listener(SEWER);
	const ReverbChain chain = Chain();
	Mix mix;
	std::vector<float> bins(32 * 32), speakers(6 * 32);
	// the stages' first run sets them up (their coefficients); the program does that itself
	Fill(mix, 0, true, bins.data());
	full.Run(bins.data());
	alone.Run(bins.data());
	REQUIRE(jet2audio::ProgramSettled(alone.engine, chain));
	REQUIRE(jet2audio::StagesInPlace(alone.engine, chain));
	std::vector<jet2audio::ScratchLine> lines;
	int wet = 0;
	for (int frame = 1; frame < 12000; frame++) {
		bool sends = frame % 3000 < 2000;   // sends, then the tail alone
		if (frame % 2500 == 0) {            // the listener changes, as from one part of the sewers to the next
			const auto & listener = frame % 5000 ? Preset((uint32_t)frame) : SEWER;
			full.Listener(listener);
			alone.Listener(listener);
		}
		Fill(mix, (uint32_t)frame, sends, bins.data());
		full.Run(bins.data());
		jet2audio::To24Scaled(bins.data(), 0.5f, alone.engine.x + MIX_BINS, 32 * 32);
		REQUIRE(jet2audio::RunReverbAlone(alone.engine, chain, known, FRAME_BUDGET, lines));
		jet2audio::DirectSpeakersFromWords(alone.engine.x + MIX_BINS, speakers.data());
		int at = Difference(full.speakers, speakers, 0);
		if (at >= 0)
			FAIL("frame " << frame << ": speaker " << at / 32 << " sample " << at % 32 << " engine " << full.speakers[at]
				<< " reverb alone " << speakers[at]);
		// the states of the reverb and the stages, and the buffers between the stages, stay the engine's too
		for (int i = 0; i < ReverbChain::EFFECTS; i++) {
			uint32_t from = chain.effects[i].stateWord, to = chain.effects[i + 1 < ReverbChain::EFFECTS ? i + 1 : i].stateWord;
			if (i + 1 == ReverbChain::EFFECTS) to = from + 28;
			REQUIRE(memcmp(full.engine.x + from, alone.engine.x + from, (to - from) * 4) == 0);
		}
		REQUIRE(memcmp(full.engine.x + 0x81E, alone.engine.x + 0x81E, (0x99E - 0x81E) * 4) == 0);
		std::vector<float> direct(6 * 32);
		jet2audio::DirectSpeakers(bins.data(), direct.data());
		if (Difference(speakers, direct, 16) >= 0) wet++;
	}
	CHECK(wet > 6000);           // the reverb was heard: the comparison is not of silence
	CHECK(lines.size() == 14);   // the reverb's delay lines, seen from its transfers
}

namespace {

// The whole program on one processor and the path on another, frame by frame, with the same input.
struct Pair {
	Processor whole, ours;
	EffectsPath path{ EffectsMode::Auto };
	Mix mix;
	std::vector<float> bins = std::vector<float>(32 * 32), speakers = std::vector<float>(6 * 32);
	int room = -10000, engineFrames = 0, frameNumber = 0;

	Pair() { path.ImageLoaded(Chain()); }
	void Listener(const reference::I3dl2Listener & l) {
		whole.Listener(l);
		ours.Listener(l);
		room = l.room;
	}
	// One frame on both; the largest difference between their speakers in steps of 24 bits.
	int Frame(bool sends, int otherBin = -1) {
		Fill(mix, (uint32_t)frameNumber++, sends, bins.data());
		if (otherBin >= 0) bins[otherBin * 32 + 7] = 0.1f;
		whole.Run(bins.data());
		if (!path.Shortcut(bins.data(), speakers.data(), ours.engine, GainsWord(), reference::SCRATCH_DELAYS, room)) {
			ours.Run(bins.data());
			path.EngineRan(bins.data(), ours.speakers.data());
			speakers = ours.speakers;
			engineFrames++;
		}
		float worst = 0;
		for (int i = 0; i < 6 * 32; i++) worst = std::max(worst, fabsf(whole.speakers[i] - speakers[i]) / LSB);
		return (int)worst;
	}
};

}  // namespace

TEST_CASE("into the sewers and out, nothing sent outside them: the path is the whole program, bit for bit on the first visit") {
	if (!Load()) return;
	std::unique_ptr<Pair> p(new Pair);
	// boot: the game's first listener is NOREVERB; the reverb settles on it, then the path is direct
	p->Listener(NO_REVERB);
	for (int n = 0; n < 1000; n++) REQUIRE(p->Frame(false) == 0);
	CHECK(p->engineFrames == 1);
	CHECK(p->path.ReverbFrames() == EffectsPath::SETTLE_FRAMES);
	CHECK(p->path.DirectFrames() == 1000 - 1 - EffectsPath::SETTLE_FRAMES);

	// Truncation never takes a reverb to 0: after a visit both keep a step of 24 bits or so in their rings, and once ours has
	// stopped not the same one. The whole program lets it go on the next entry. From the first stop on that is the
	// tolerance: LEFT, -90 dB of full scale (measured: 128 on the second visit, 256 on the third).
	constexpr int LEFT = 512;
	int left = 0;   // the largest difference from the first stop on
	for (int visit = 0; visit < 3; visit++) {
		CAPTURE(visit);
		const int tolerance = visit ? LEFT : 0;
		auto same = [&](bool sends) {
			int d = p->Frame(sends);
			if (visit) left = std::max(left, d);
			return d <= tolerance;
		};
		p->Listener(SEWER);
		for (int n = 0; n < 1000; n++) REQUIRE(same(false));   // settled, nothing sent: direct
		// sends and pauses, then a long tail: the reverb never goes quiet while its outputs are open
		uint64_t before = p->path.ReverbFrames();
		for (int n = 0; n < 3000; n++) REQUIRE(same(n % 1000 < 600));
		for (int n = 0; n < 6000; n++) REQUIRE(same(false));
		CHECK(p->path.ReverbFrames() - before >= 9000);
		CHECK(p->path.ReverbHolds());

		// out while it rings: the same sound at once, and the reverb runs on until its lines are quiet
		for (int n = 0; n < 500; n++) REQUIRE(same(true));
		p->Listener(NO_REVERB);
		int drained = -1;
		for (int n = 0; n < 9000; n++) {
			int d = p->Frame(false);
			REQUIRE(d <= (drained < 0 ? tolerance : 1));
			left = std::max(left, d);
			if (drained < 0 && !p->path.ReverbHolds()) drained = n;
		}
		MESSAGE("the reverb's lines were quiet " << drained << " frames after the listener left");
		REQUIRE(drained > 1000);      // it did wait for them
		REQUIRE(drained < 7000);
		uint64_t stopped = p->path.ReverbFrames();
		for (int n = 0; n < 2000; n++) REQUIRE(p->Frame(false) <= 1);
		CHECK(p->path.ReverbFrames() == stopped);
	}
	MESSAGE("after the first stop: at most " << left << " steps of 24 bits from the whole program");
	CHECK(p->engineFrames == 1);   // the set-up frame: each change of the listener is taken up natively

	// a sound on a bin only the whole program plays, mid-sewer: the engine takes over with the reverb's memory. (Bin 11:
	// on bin 12 even two whole programs differ by how long they have run.)
	p->Listener(SEWER);
	for (int n = 0; n < 500; n++) REQUIRE(p->Frame(n > 0) <= LEFT);
	for (int n = 0; n < 200; n++) REQUIRE(p->Frame(true, 11) <= LEFT);
	for (int n = 0; n < 2000; n++) REQUIRE(p->Frame(true) <= LEFT);
	CHECK(p->engineFrames >= 208);
}

TEST_CASE("in the sewers with little sound queued: the reverb stays, through changes of the listener too") {
	if (!Load()) return;
	std::unique_ptr<Pair> p(new Pair);
	p->Listener(SEWER);
	p->path.Queued(6);
	REQUIRE(p->Frame(true) == 0);
	REQUIRE(p->Frame(true) == 0);
	p->path.Queued(0);
	for (int n = 0; n < 6000; n++) {
		if (n % 700 == 0) p->Listener(SEWER);
		REQUIRE(p->Frame(true) == 0);
	}
	CHECK(p->path.DryFrames() == 0);
	CHECK(p->path.ReverbFrames() == 6001);
	CHECK(p->engineFrames == 1);
}

TEST_CASE("the listener set anew right after the image's first frame: the reverb is known all the same") {
	if (!Load()) return;
	std::unique_ptr<Pair> p(new Pair);
	p->Listener(NO_REVERB);
	REQUIRE(p->Frame(false) == 0);
	p->Listener(SEWER);
	for (int n = 0; n < 1000; n++) REQUIRE(p->Frame(true) == 0);
	p->path.Queued(0);   // from here on only the native reverb may run
	for (int n = 0; n < 1000; n++) REQUIRE(p->Frame(true) == 0);
	CHECK(p->engineFrames == 2);
	CHECK(p->path.DryFrames() == 0);
}

TEST_CASE("in the sewers with little sound queued: the whole program gives way for a second") {
	if (!Load()) return;
	std::unique_ptr<Pair> p(new Pair);
	p->Listener(SEWER);
	p->path.Queued(6);
	for (int n = 0; n < 2000; n++) REQUIRE(p->Frame(true) == 0);
	p->path.Queued(1);
	// Sound on a bin that only the whole program plays. So the speakers' bins alone for a second, and then the reverb from
	// silence.
	std::vector<float> direct(6 * 32);
	for (int n = 0; n < EffectsPath::DRY_FRAMES; n++) {
		p->Frame(true, n ? -1 : 11);
		p->path.Queued(6);
		jet2audio::DirectSpeakers(p->bins.data(), direct.data());
		REQUIRE(Difference(p->speakers, direct, 0) < 0);
	}
	// silence in, silence out: of the time before, only the samples in the filters are left (measured: 600 steps, -83 dB)
	const uint64_t before = p->path.ReverbFrames();
	float loudest = 0;
	for (int n = 0; n < 200; n++) {
		p->Frame(false);
		jet2audio::DirectSpeakers(p->bins.data(), direct.data());
		for (int i = 0; i < 6 * 32; i++) loudest = std::max(loudest, fabsf(p->speakers[i] - direct[i]) / LSB);
	}
	CHECK(loudest < 1024);
	int wet = 0;
	for (int n = 0; n < 1000; n++) {
		p->Frame(true);
		jet2audio::DirectSpeakers(p->bins.data(), direct.data());
		wet += Difference(p->speakers, direct, 16) >= 0;
	}
	CHECK(wet > 500);
	CHECK(p->path.ReverbFrames() - before >= 1000);
}

TEST_CASE("sends outside the sewers: what the whole program's reverb keeps of them is heard on entering, ours is not") {
	if (!Load()) return;
	// Outside, the whole program's reverb takes what is sent (the room level only shuts its outputs), and its filters and
	// lines come to rest on a residue of it, which the sewer's parameters release. Ours does not run then.
	for (int quietBefore : { 0, 6000 }) {
		CAPTURE(quietBefore);
		std::unique_ptr<Pair> p(new Pair);
		p->Listener(NO_REVERB);
		for (int n = 0; n < 1000; n++) REQUIRE(p->Frame(true) == 0);
		for (int n = 0; n < quietBefore; n++) REQUIRE(p->Frame(false) == 0);
		p->Listener(SEWER);
		int early = 0, late = 0;
		for (int n = 0; n < 9000; n++) {
			int d = p->Frame(n >= 3000 && n % 1000 < 600);
			int & worst = n < 3000 ? early : late;
			worst = std::max(worst, d);
		}
		MESSAGE("entering after " << quietBefore << " quiet frames: at most " << early << " steps of 24 bits in the first 2 s, "
			<< late << " after");
		CHECK(early < (quietBefore ? 4096 : 131072));  // -66 dB, -36 dB of full scale: measured 2105 and 103693
		CHECK(late < early / 4);                        // dying away with the reverb's decay
	}
}
