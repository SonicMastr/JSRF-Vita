// The DMA engine (gp_dma.cpp) against the interpreter's: random lists of transfers, with every place a transfer can
// begin or end at the edge of a memory, of the mix bins' second address or of a buffer.
#include <doctest.h>

#include "compare.h"
#include "random_state.h"

using jet2audio::GpEngine;

namespace {

constexpr uint32_t SCRATCH_BYTES = 0x3000;
constexpr uint32_t NEXT = 0xFFFFD4, CONTROL = 0xFFFFD6;
constexpr uint32_t START = 1, FREEZE = 3, UNFREEZE = 4;

// An address of the DMA engine, usually near one of the edges in its address space.
uint32_t MemoryAddress(audio_test::Random & random) {
	static constexpr uint32_t EDGES[] = { 0, 0xC00, 0x1000, 0x1400, 0x1800, 0x2000, 0x2800, 0x3800 };
	if (random.chance(40)) return random.below(0x3900);
	const uint32_t edge = EDGES[random.below(8)], before = random.below(60);
	return edge < before ? 0 : edge - before;
}

struct List {
	uint32_t address;                 // of the first node
	std::vector<uint32_t> words;      // the nodes, one behind the other
};

List RandomList(audio_test::Random & random) {
	List list;
	const uint32_t nodes = 1 + random.below(3);
	list.address = random.below(0xA00);
	for (uint32_t n = 1; n <= nodes; n++) {
		const bool interleaved = random.chance(20);
		uint32_t format = random.chance(97) ? (random.chance(50) ? 1 : random.chance(50) ? 2 : 6) : random.below(8);
		uint32_t buffer = random.chance(97) ? 14 + random.below(2) : random.below(16);
		uint32_t count = random.chance(80) ? random.below(80) : random.below(3000);
		if (interleaved) count = random.below(40) << 4 | random.below(8);
		const uint32_t control = (interleaved ? 1u : 0u) | random.below(2) << 1 | random.below(2) << 4 | buffer << 5 |
			format << 10 | (random.next() & 0x3E00C);
		const uint32_t unit = random.chance(90) ? 4 : 1;   // offsets and sizes that split a word are rare
		const uint32_t size = (1 + random.below(0x400)) * unit;
		list.words.insert(list.words.end(), { n == nodes ? 0x4000 : list.address + 7 * n, control, count,
			MemoryAddress(random), random.below(0x600) * unit, random.below(SCRATCH_BYTES / 4) * unit, size - 1 });
	}
	return list;
}

}  // namespace

TEST_CASE("lists of DMA transfers move what the interpreter's move") {
	static Dsp56300 reference;
	static GpEngine engine;
	audio_test::Random random(12);
	uint64_t moved = 0;
	for (int trial = 0; trial < 6000; trial++) {
		audio_test::RandomMemory(random, reference, engine);
		if (trial == 0 || random.chance(5)) {
			for (uint32_t i = 0; i < GpEngine::PSIZE; i++) reference.p[i] = engine.p[i] = random.word();
		}
		reference.scratch.resize(SCRATCH_BYTES);
		for (uint8_t & byte : reference.scratch) byte = (uint8_t)random.next();
		engine.scratch = reference.scratch;
		const List list = RandomList(random);
		for (size_t i = 0; i < list.words.size(); i++) reference.x[list.address + i] = engine.x[list.address + i] = list.words[i];
		reference.failed = engine.failed = false;
		reference.interrupts = engine.interrupts = 0;
		const bool frozen = random.chance(3);
		for (const auto & write : std::initializer_list<std::pair<uint32_t, uint32_t>>{ { NEXT, list.address },
				 { CONTROL, frozen ? FREEZE : UNFREEZE }, { CONTROL, START } }) {
			reference.WriteX(write.first, write.second);
			engine.WriteX(write.first, write.second);
		}
		if (frozen) CHECK(engine.interrupts == 0);
		const std::string difference = audio_test::Compare(reference, engine, true, true);
		std::string words;
		for (uint32_t word : list.words) words += std::to_string(word) + " ";
		REQUIRE_MESSAGE(difference.empty(), "list ", trial, " at ", list.address, ": ", words, ": ", difference);
		moved = engine.dmaWords;
	}
	CHECK(moved > 1000000);
}
