// Each native loop on each of its places in the user's effects image, from random registers and memory, with the
// scaling, saturation and rounding modes, modulo addressing and small counts: the engine with kernels must leave
// exactly what the interpreter leaves. JSRF_DISC names the user's disc.
#include <map>

#include <doctest.h>

#include "compare.h"
#include "gp_kernels.h"
#include "image_run.h"

using jet2audio::GpEngine;
using namespace audio_test;

namespace {

struct Site {
	uint32_t at, last;
	const jet2audio::Kernel * kernel;
	int countRegister;  // the register that counts the loop, or -1
};

std::vector<Site> FindSites(const uint32_t * p) {
	std::vector<Site> sites;
	for (uint32_t at = PROCESS_ENTRY; at + 2 < Dsp56300::PSIZE; at++) {
		jet2audio::Instruction in = jet2audio::Decode(p[at], p[at + 1], at);
		if (in.kind != jet2audio::Kind::Do) continue;
		uint32_t first = at + in.length;
		uint32_t last = in.relative ? (at + jet2audio::SignedWord(in.value)) & 0xFFFFFF : in.value;
		if (last < first || last + 1 >= Dsp56300::PSIZE) continue;
		const jet2audio::Kernel * kernel = jet2audio::FindKernel(p, first, last);
		if (kernel) sites.push_back({ at, last, kernel, in.countInRegister ? (int)in.source : -1 });
	}
	return sites;
}

// Addresses that stay inside memory for a few hundred steps: the loops do not wrap or bound them themselves.
RegisterState TameRegisters(Random & random) {
	RegisterState s = RandomRegisters(random, false, true);
	for (int i = 0; i < 8; i++) {
		s.g[jet2audio::REG_CODE_R0 + i] = 0x100 + random.below(random.chance(20) ? 8 : 0x300);
		if (random.chance(20)) s.g[jet2audio::REG_CODE_R0 + i] = 0x100 + random.below(8) * 4;
		uint32_t n = random.below(5);
		if (random.chance(20)) n = (0 - n) & 0xFFFFFF;
		s.g[jet2audio::REG_CODE_N0 + i] = n;
		if (random.chance(10)) s.g[jet2audio::REG_CODE_M0 + i] = 0x7F;  // modulo 128
	}
	return s;
}

}  // namespace

TEST_CASE("every native loop matches the interpreter from random states") {
	std::vector<uint8_t> image = ReadImage();
	if (image.empty()) {
		MESSAGE("SKIPPED: set JSRF_DISC to test the native loops");
		return;
	}
	REQUIRE(reference::LoadImage(image));
	Dsp56300 & reference = *reference::s_gp;
	std::vector<Site> sites = FindSites(reference.p);
	REQUIRE(sites.size() >= 20);

	static GpEngine engine;
	CopyProcessor(reference, engine);
	const std::vector<uint32_t> program(reference.p, reference.p + Dsp56300::PSIZE);

	std::map<std::string, int> compared, total;
	int failures = 0;
	Random random(5);
	for (const Site & site : sites) {
		for (int trial = 0; trial < 300 && failures < 10; trial++) {
			RandomMemory(random, reference, engine);
			if (random.chance(50))  // small values: delay times and positions that stay inside memory
				for (uint32_t i = 0; i < Dsp56300::XSIZE; i++) reference.x[i] = engine.x[i] = random.below(0x400);
			RegisterState state = TameRegisters(random);
			if (site.countRegister >= 0) state.g[site.countRegister] = 1 + random.below(40);
			Apply(state, reference, engine);
			memcpy(reference.p, program.data(), sizeof reference.p);
			reference.p[site.last + 1] = 0x00000C;  // rts after the loop
			memcpy(engine.p, reference.p, sizeof engine.p);
			reference.CodeChanged();
			engine.CodeChanged();
			reference.interrupts = engine.interrupts = 0;
			reference.executed = engine.executed = random.next();
			engine.kernelSkipped = 0;
			bool a = reference.Call(site.at, 100000);
			bool b = engine.Call(site.at, 100000);
			total[site.kernel->name]++;
			if (!a) continue;  // addresses outside memory: kernels promise nothing there
			compared[site.kernel->name]++;
			std::string difference = Compare(reference, engine);
			if (!difference.empty() || !b || !engine.kernelSkipped) {
				failures++;
				CHECK_MESSAGE(false, site.kernel->name, " at ", site.at, " trial ", trial, ": ", difference,
					engine.kernelSkipped ? "" : " (the loop did not run)");
			}
		}
	}
	CHECK(failures == 0);
	for (const auto & entry : total) {
		CAPTURE(entry.first);
		CHECK(compared[entry.first] >= entry.second / 4);
	}
	MESSAGE("loop places with a native kernel: " << sites.size());
}
