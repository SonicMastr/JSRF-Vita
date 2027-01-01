// The global processor's DMA engine. A program gives it a list of nodes in the processor's memory; each moves a block
// between that memory and the scratch memory, where the delay lines are. The effects' reverb moves most of its delay
// lines this way every frame.
//
// A node is seven words: the next node, the control word, the count, the address in the processor's memory, and of the
// scratch memory an offset, the buffer's start and its size less one. A list runs whole when it is started: the
// programs start one and then wait for its end, so they cannot tell. Jet2's interpreter does the same.
#include <stdio.h>

#include "gp_engine.h"
#include "mixer_math.h"

namespace jet2audio {
namespace {

constexpr uint32_t NODE_WORDS = 7;
constexpr uint32_t OFFSET_WORD = 4;         // the node's word that a finished transfer may move on
constexpr uint32_t END_OF_LIST = 1 << 14;   // in a node's address
constexpr int MOST_NODES = 4096;            // of one list: a list that never ends would hang the mixer

enum Buffer : uint32_t { CIRCULAR = 14, STRAIGHT = 15 };

// A place in the processor's memory.
struct Place {
	int space;
	uint32_t at;
};

// The DMA engine sees the three memories one after the other in an address space of its own.
bool Locate(uint32_t address, Place & place) {
	static constexpr struct { uint32_t first, words; } MEMORY[] = {
		{ 0x0000, GpEngine::XSIZE }, { 0x1800, GpEngine::YSIZE }, { 0x2800, GpEngine::PSIZE },
	};
	for (int space = 0; space < 3; space++) {
		const uint32_t at = address - MEMORY[space].first;   // wraps below the first word, and is then too large
		if (at >= MEMORY[space].words) continue;
		place = { space, at };
		return true;
	}
	return false;
}

// n % size. Nearly always n is below it, and the Cortex-A9 has no instruction to divide with.
inline uint32_t Wrapped(uint32_t n, uint32_t size) { return n < size ? n : n % size; }

struct Transfer {
	Place memory;
	uint32_t words, channels;
	uint32_t offset, base, size;   // of the scratch buffer, in bytes
	uint32_t buffer;               // CIRCULAR or STRAIGHT
	uint32_t item;                 // bytes a word takes in the scratch memory: 2 (its high bits) or 4
	bool toScratch, interleaved, keepsOffset;

	// The scratch byte of the transfer's byte n.
	uint32_t ScratchAt(uint32_t n) const {
		return base + (buffer == CIRCULAR ? Wrapped(offset + n, size) : offset + n);
	}
};

// Reads a node's words. False for a transfer that no effects program was seen to ask for.
bool Describe(const uint32_t (&node)[NODE_WORDS], Transfer & t) {
	const uint32_t control = node[1], count = node[2];
	t.toScratch = control & 2;
	t.interleaved = (control & 1) && t.toScratch;
	t.keepsOffset = control & 0x10;
	t.buffer = control >> 5 & 15;
	t.offset = node[OFFSET_WORD];
	t.base = node[5];
	t.size = node[6] + 1;
	// interleaved: so many samples of so many channels, one channel after the other in the processor's memory
	t.channels = t.interleaved ? (count & 15) + 1 : 1;
	t.words = t.interleaved ? (count >> 4) * t.channels : count;
	switch (control >> 10 & 7) {   // the format in the scratch memory
	case 1: t.item = 2; break;     // 16 bits
	case 2:                        // 24 bits, in either half of a dword's order
	case 6: t.item = 4; break;
	default: return false;
	}
	return (t.buffer == CIRCULAR || t.buffer == STRAIGHT) && Locate(node[3], t.memory);
}

// `count` words between one piece of X or Y memory and one of the scratch memory.
void MovePiece(uint32_t * words, uint8_t * bytes, uint32_t count, const Transfer & t) {
	if (t.item == 4 && t.toScratch) {
		memcpy(bytes, words, 4 * (size_t)count);
		return;
	}
	for (; t.item == 4 && count >= 4; count -= 4, words += 4, bytes += 16) {
		Ints four;
		memcpy(&four, bytes, sizeof four);
		four &= (int32_t)WORD_MASK;
		memcpy(words, &four, sizeof four);
	}
	for (; count != 0; count--, words++, bytes += t.item) {
		if (t.item == 4) {
			memcpy(words, bytes, 4);
			*words &= WORD_MASK;
		} else if (t.toScratch) {
			const uint16_t high = (uint16_t)(*words >> 8);
			memcpy(bytes, &high, 2);
		} else {
			uint16_t high;
			memcpy(&high, bytes, 2);
			*words = (uint32_t)high << 8;
		}
	}
}

// Brings the cache lines of a piece of 16 words into the cache.
inline void FetchAhead(const uint8_t * bytes) {
	constexpr int CACHE_LINE = 32, PIECE = 64;
	for (int at = 0; at <= PIECE; at += CACHE_LINE) __builtin_prefetch(bytes + at);
}

void Note(std::vector<ScratchLine> & lines, const Transfer & t) {
	for (const ScratchLine & line : lines)
		if (line.base == t.base && line.size == t.size) return;
	lines.push_back({ t.base, t.size, t.item });
}

// The transfer's words where they are kept, when they are X or Y memory and follow each other here too; else null.
uint32_t * InOnePiece(GpEngine & e, const Transfer & t) {
	const uint32_t first = t.memory.at, last = first + t.words - 1;
	uint32_t * const words = e.DataWord(t.memory.space, first);
	if (!words || e.DataWord(t.memory.space, last) != words + (t.words - 1)) return nullptr;
	// from before the bins' second address to behind it: only the ends are in their places
	const bool across = first < GpEngine::BINS_SEEN && last >= GpEngine::BINS_SEEN + GpEngine::BIN_WORDS;
	return t.memory.space == SPACE_X && across ? nullptr : words;
}

// The usual transfer: X or Y memory in one piece, the scratch memory in one or, around the end of a circular buffer,
// two. False when it is not of that kind, and nothing was moved.
bool MoveWhole(GpEngine & e, const Transfer & t) {
	if (t.interleaved || t.words == 0) return false;
	uint32_t * const words = InOnePiece(e, t);
	if (!words) return false;
	const uint64_t bytes = (uint64_t)t.words * t.item, room = e.scratch.size();
	uint8_t * const scratch = e.scratch.data();
	if (t.buffer == STRAIGHT) {
		const uint64_t start = (uint64_t)t.base + t.offset;
		if (start + bytes > room) return false;
		MovePiece(words, scratch + start, t.words, t);
		return true;
	}
	if ((uint64_t)t.base + t.size > room || bytes > t.size || ((t.size | t.offset) & (t.item - 1)) != 0) return false;
	const uint32_t start = Wrapped(t.offset, t.size);
	uint32_t before = (t.size - start) >> (t.item == 4 ? 2 : 1);   // words up to the buffer's end
	if (before > t.words) before = t.words;
	MovePiece(words, scratch + t.base + start, before, t);
	MovePiece(words + before, scratch + t.base, t.words - before, t);
	return true;
}

// Any transfer, a word at a time. Words past the end of the scratch memory are left out.
void MoveWords(GpEngine & e, const Transfer & t) {
	const uint32_t samples = t.words / t.channels;
	for (uint32_t n = 0; n < t.words; n++) {
		const uint32_t scratchAt = t.ScratchAt(n * t.item);
		if (scratchAt + t.item > e.scratch.size()) continue;
		// the scratch memory has a sample of each channel in turn
		const uint32_t at = t.memory.at + (t.interleaved ? n % t.channels * samples + n / t.channels : n);
		uint32_t word = t.toScratch ? e.ReadMemory(t.memory.space, at) : 0;
		MovePiece(&word, &e.scratch[scratchAt], 1, t);
		if (!t.toScratch) e.WriteMemory(t.memory.space, at, word);
	}
}

}  // namespace

void GpEngine::CommandDma(uint32_t command) {
	constexpr uint32_t STATE = DMA_RUNNING | DMA_STOPPED;
	switch (command) {
	case 1:   // start
		dma.control = (dma.control & ~STATE) | DMA_RUNNING;
		RunDma();
		break;
	case 2:   // stop
		dma.control = (dma.control & ~STATE) | DMA_STOPPED;
		break;
	case 3: dma.control |= DMA_FROZEN; break;
	case 4: dma.control &= ~DMA_FROZEN; break;
	}
}

void GpEngine::RunList(uint32_t address) {
	dma.next = address;
	dma.control = (dma.control & ~(DMA_STOPPED | DMA_FROZEN)) | DMA_RUNNING;
	RunDma();
	interrupts &= ~DMA_FINISHED;   // the program takes note of the end
}

void GpEngine::RunDma() {
	if (dma.control & DMA_FROZEN) return;
	for (int nodes = 0; nodes < MOST_NODES && !(dma.next & END_OF_LIST); nodes++) {
		Place at;
		if (!Locate(dma.next & (END_OF_LIST - 1), at)) {
			Fail(reg.pc, "a program's DMA list leaves its memory");
			break;
		}
		uint32_t node[NODE_WORDS];
		for (uint32_t n = 0; n < NODE_WORDS; n++) node[n] = Load(at.space, at.at + n);
		dma.next = node[0];
		Transfer transfer;
		if (!Describe(node, transfer)) {
			static int logged;
			if (logged++ < 4) {
				char line[80];
				snprintf(line, sizeof line, "sound effects: a DMA transfer (%06X, at %06X) is not implemented",
					(unsigned)node[1], (unsigned)node[3]);
				GpLogLine(line);
			}
			continue;
		}
		if (lineRecord && transfer.toScratch && transfer.buffer == CIRCULAR) Note(*lineRecord, transfer);
		if (!MoveWhole(*this, transfer)) MoveWords(*this, transfer);
		dmaWords += transfer.words;
		if (!transfer.keepsOffset) continue;
		const uint32_t end = transfer.ScratchAt(transfer.words * transfer.item) - transfer.base;
		Store(at.space, at.at + OFFSET_WORD, end);
		// The next frame goes on from there. The lines are spread over three quarters of a megabyte, so every piece would
		// have to be waited for.
		if ((uint64_t)transfer.base + transfer.size <= scratch.size()) FetchAhead(scratch.data() + transfer.base + end);
	}
	interrupts |= DMA_FINISHED;
}

}  // namespace jet2audio
