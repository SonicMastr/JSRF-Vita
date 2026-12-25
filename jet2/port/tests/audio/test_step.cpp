// One instruction at a time, random words from random states: the engine must leave exactly what the interpreter
// leaves. Jet2's interpreter is compiled from the user's clone. JSRF_AUDIO_EXHAUSTIVE=1 runs every one of the 2^24
// words (some minutes) instead of a random sample.
#include <stdlib.h>

#include <doctest.h>

#include "compare.h"
#include "random_state.h"

using jet2audio::GpEngine;

namespace {

struct Pair {
	Dsp56300 reference;
	GpEngine engine;
	std::vector<uint32_t> x, y, p;
	Pair() {
		reference.scratch.assign(0x2000, 0);
		engine.scratch.assign(0x2000, 0);
		audio_test::Random random(7);
		audio_test::RandomMemory(random, reference, engine);
		for (uint32_t i = 0; i < Dsp56300::PSIZE; i++) reference.p[i] = engine.p[i] = random.word();
		x.assign(reference.x, reference.x + Dsp56300::XSIZE);
		y.assign(reference.y, reference.y + Dsp56300::YSIZE);
		p.assign(reference.p, reference.p + Dsp56300::PSIZE);
	}
	void restore() {
		memcpy(reference.x, x.data(), sizeof reference.x);
		memcpy(engine.x, x.data(), sizeof engine.x);
		memcpy(reference.y, y.data(), sizeof reference.y);
		memcpy(engine.y, y.data(), sizeof engine.y);
		memcpy(reference.p, p.data(), sizeof reference.p);
		memcpy(engine.p, p.data(), sizeof engine.p);
	}
};

// Runs word (followed by next) at `at` on both from a random state; returns the difference.
std::string Step(Pair & pair, uint32_t word, uint32_t next, uint32_t at, audio_test::Random & random) {
	Dsp56300 & reference = pair.reference;
	GpEngine & engine = pair.engine;
	audio_test::Apply(audio_test::RandomRegisters(random, true, true), reference, engine);
	reference.p[at] = engine.p[at] = word;
	reference.p[at + 1] = engine.p[at + 1] = next;
	reference.CodeChanged();
	engine.CodeChanged();
	// DMA lists that end at once, unless the instruction itself points the engine elsewhere
	reference.dmaNext = engine.dma.next = 0x4000;
	reference.dmaStart = engine.dma.start = 0;
	reference.dmaControl = engine.dma.control = 0;
	reference.dmaConfig = engine.dma.config = 0;
	reference.interrupts = engine.interrupts = random.chance(50) ? 0x80 : 0;
	reference.executed = engine.executed = random.next();

	const auto & op = reference.Decode(at);
	reference.pc = at + op.len;
	reference.Exec(op, at);
	engine.Step(at);
	std::string difference = audio_test::Compare(reference, engine);
	pair.restore();
	return difference;
}

bool Exhaustive() {
	const char * v = getenv("JSRF_AUDIO_EXHAUSTIVE");
	return v && atoi(v);
}

}  // namespace

TEST_CASE("every word decodes and runs as the interpreter's does") {
	static Pair pair;
	audio_test::Random random(Exhaustive() ? 3 : 1);
	uint32_t failures = 0;
	const uint32_t trials = Exhaustive() ? 1u << 24 : 600000;
	for (uint32_t i = 0; i < trials && failures < 10; i++) {
		uint32_t word = i;
		if (!Exhaustive()) {
			word = random.next() & 0xFFFFFF;
			if (i & 1) word &= 0x0FFFFF;  // half of them without a parallel move's top bits
		}
		uint32_t next = random.chance(50) ? random.below(Dsp56300::PSIZE) : random.next() & 0xFFFFFF;
		uint32_t at = random.below(Dsp56300::PSIZE - 2);
		std::string difference = Step(pair, word, next, at, random);
		if (!difference.empty()) {
			failures++;
			const std::string where = difference;
			CHECK_MESSAGE(difference.empty(), "word ", word, " next ", next, " at ", at, " trial ", i, ": ", where);
		}
	}
	CHECK(failures == 0);
}
