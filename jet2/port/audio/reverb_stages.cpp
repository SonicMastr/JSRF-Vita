// The stages after the reverb, natively, and the reverb's silence (reverb_stages.h).
//
// The arithmetic is the DSP56300's: a 24-bit word is a signed fraction, a product is doubled into a 56-bit accumulator
// whose high word (bits 47..24) is what a store writes, saturated when the value does not fit (truncation, toward minus
// infinity). Saturation mode, which effects 1 and 6-9 turn on, also saturates every result to 48 bits.
#include "reverb_stages.h"

#include <string.h>

#include "gp_math.h"
#include "mixer_math.h"

namespace jet2audio {
namespace {

constexpr uint32_t FRAME = 32;
constexpr uint32_t PROGRAM = 0x171;          // where the program starts: effect 0
constexpr uint32_t STATE_WORDS = 136;        // of effect 0's state that the listener's parameters fill
constexpr uint32_t BINS_AT = 0x1400;         // the mix bins' place in X memory (also seen at 0xC00)
constexpr uint32_t STAGE_CODE[] = { 0x73, 0x24, 0x24, 0x24, 0x24, 0x27, 0x27, 0x27, 0x27 };  // effects 1-9, words
constexpr int32_t QUIET = 1;                 // the largest magnitude that counts as silence
constexpr uint32_t CROSSTALK_DELAY = 11;     // samples

// Words of a stage's state, by their offset (the image's code).
enum : uint32_t {
	SETUP = 4,                                             // bit 0: set up; bit 1: add rather than overwrite
	CROSSTALK_IN = 5, CROSSTALK_OUT = 9, CROSSTALK_RING = 13, CROSSTALK_FILTER = 24, CROSSTALK_PAIR = 25,
	CROSSTALK_INDEX_1 = 37, CROSSTALK_INDEX_2 = 62, CROSSTALK_C0 = 63, CROSSTALK_C1 = 64,
	SPLIT_SOURCE = 5, SPLIT_TARGETS = 6, SPLIT_COUNT = 14, SPLIT_GAINS = 15, SPLIT_POINTER = 24,
	MIX_A = 5, MIX_B = 6, MIX_TARGET = 7, MIX_GAIN = 9,
};
constexpr uint32_t SPLIT_TARGETS_MOST = SPLIT_COUNT - SPLIT_TARGETS;

struct Memory {
	uint32_t * x;
	uint32_t & At(uint32_t address) { return x[GpEngine::XIndex(address)]; }
	int64_t Wide(uint32_t address) { return FromWord(At(address)); }
};

int64_t Saturate48(int64_t v) { return FitsIn48(v) ? v : Nearest48(v); }

// An accumulator stored as a word.
uint32_t Word(int64_t a) { return FitsIn48(a) ? MiddleWord(a) : NearestWord(a); }

// The buffers between the stages that this frame wrote, which the program's effect 16 zeroes afterwards.
struct Buffers {
	uint32_t at[32];
	int count = 0;
	void Wrote(uint32_t address) {
		if (GpEngine::XIndex(address) >= BINS_AT) return;  // a mix bin
		for (int i = 0; i < count; i++)
			if (at[i] == address) return;
		if (count < 32) at[count++] = address;
	}
	void Clear(Memory & m) const {
		for (int i = 0; i < count; i++)
			for (uint32_t k = 0; k < FRAME; k++) m.At(at[i] + k) = 0;
	}
};

// One pair of the crosstalk: each output gets its input and the other's past, delayed and filtered. The image keeps the
// first coefficient in y0 and then loads the stage's flag word into y0 for the rest of the frame; so do we.
void CrosstalkPair(Memory & m, uint32_t s, uint32_t pair, uint32_t indexWord, bool add, Buffers & buffers) {
	uint32_t in1 = m.At(s + CROSSTALK_IN + 2 * pair), in2 = m.At(s + CROSSTALK_IN + 2 * pair + 1);
	uint32_t out1 = m.At(s + CROSSTALK_OUT + 2 * pair), out2 = m.At(s + CROSSTALK_OUT + 2 * pair + 1);
	uint32_t ring1 = s + CROSSTALK_RING + pair * CROSSTALK_PAIR, ring2 = ring1 + 12;
	uint32_t filter = s + CROSSTALK_FILTER + pair * CROSSTALK_PAIR, index = m.At(s + indexWord);
	uint32_t coefficient = m.At(s + CROSSTALK_C0), feedback = m.At(s + CROSSTALK_C1);
	buffers.Wrote(out1);
	buffers.Wrote(out2);
	for (uint32_t i = 0; i < FRAME; i++) {
		int64_t b = Saturate48(Product(coefficient, m.At(filter)));
		b = Saturate48(b + Product(feedback, m.At(ring1 + index)));
		m.At(filter) = Word(b);
		int64_t a = Saturate48(Product(coefficient, m.At(filter + 12)));
		a = Saturate48(a + Product(feedback, m.At(ring2 + index)));
		m.At(filter + 12) = Word(a);
		int64_t first = m.Wide(in1 + i), second = m.Wide(in2 + i);
		a = Saturate48(a + first);
		b = Saturate48(b + second);
		m.At(ring1 + index) = Word(a);
		m.At(ring2 + index) = Word(b);
		coefficient = m.At(s + SETUP);
		if (!add) a = first, b = second;  // the crosstalk bypassed
		a = Saturate48(a + m.Wide(out1 + i));
		b = Saturate48(b + m.Wide(out2 + i));
		m.At(out1 + i) = Word(a);
		m.At(out2 + i) = Word(b);
		index = index + 1 < CROSSTALK_DELAY ? index + 1 : 0;
	}
	m.At(s + indexWord) = index;
}

void Crosstalk(Memory & m, uint32_t s, Buffers & buffers) {
	bool add = m.At(s + SETUP) & 2;
	CrosstalkPair(m, s, 0, CROSSTALK_INDEX_1, add, buffers);
	CrosstalkPair(m, s, 1, CROSSTALK_INDEX_2, add, buffers);
}

// One source into several targets, each with its gain.
void Split(Memory & m, uint32_t s, Buffers & buffers) {
	m.At(s + SPLIT_POINTER) = s + SPLIT_GAINS;
	bool add = m.At(s + SETUP) & 2;
	uint32_t count = m.At(s + SPLIT_COUNT), source = m.At(s + SPLIT_SOURCE);
	for (uint32_t k = 0; k < count && k < SPLIT_TARGETS_MOST; k++) {
		uint32_t target = m.At(s + SPLIT_TARGETS + k), gain = m.At(s + SPLIT_GAINS + k);
		buffers.Wrote(target);
		for (uint32_t i = 0; i < FRAME; i++) {
			int64_t a = Product(gain, m.At(source + i));
			if (add) a += m.Wide(target + i);
			m.At(target + i) = Word(a);
		}
	}
}

// Two sources, with one gain, added to a target.
void Mix(Memory & m, uint32_t s, Buffers & buffers) {
	uint32_t first = m.At(s + MIX_A), second = m.At(s + MIX_B), target = m.At(s + MIX_TARGET), gain = m.At(s + MIX_GAIN);
	buffers.Wrote(target);
	for (uint32_t i = 0; i < FRAME; i++) {
		int64_t b = m.Wide(target + i);
		b = Saturate48(b + Saturate48(Product(gain, m.At(first + i))));
		b = Saturate48(b + Saturate48(Product(gain, m.At(second + i))));
		m.At(target + i) = Word(b);
	}
}

bool Small(uint32_t word) {
	int32_t v = SignedWord(word);
	return v >= -QUIET && v <= QUIET;
}

}  // namespace

bool ChainUsable(const ReverbChain & chain, uint32_t reverbGainsWord) {
	const EffectPlace & reverb = chain.effects[0];
	if (reverb.codeAt != PROGRAM || !reverb.codeWords) return false;
	for (int i = 1; i < ReverbChain::EFFECTS; i++) {
		const EffectPlace & before = chain.effects[i - 1], & stage = chain.effects[i];
		if (stage.codeAt != before.codeAt + before.codeWords || stage.codeWords != STAGE_CODE[i - 1]) return false;
		if (!stage.stateWord || stage.stateWord + 2 * CROSSTALK_C1 >= BINS_AT) return false;
	}
	return reverbGainsWord >= reverb.stateWord && reverbGainsWord < reverb.stateWord + STATE_WORDS;
}

bool ProgramSettled(const GpEngine & gp, const ReverbChain & chain) {
	// bit 2 of the reverb's flags: the host has given it new parameters (CommitListener)
	if ((gp.x[chain.effects[0].stateWord + SETUP] & 5) != 1) return false;
	for (int i = 1; i < ReverbChain::EFFECTS; i++)
		if (!(gp.x[chain.effects[i].stateWord + SETUP] & 1)) return false;
	return !(gp.reg.r[REG_CODE_SR] & 0xC00);  // the scaling bits, which would change what a store writes
}

bool RunReverbAlone(GpEngine & gp, const ReverbChain & chain, uint64_t budget, std::vector<ScratchLine> & lines) {
	gp.interrupts &= ~0x80u;
	gp.lineRecord = &lines;
	bool ran = gp.CallRange(PROGRAM, chain.effects[1].codeAt, budget);
	gp.lineRecord = nullptr;
	if (!ran) return false;
	Memory m = { gp.x };
	Buffers buffers;
	Crosstalk(m, chain.effects[1].stateWord, buffers);
	for (int i = 2; i <= 5; i++) Split(m, chain.effects[i].stateWord, buffers);
	for (int i = 6; i <= 9; i++) Mix(m, chain.effects[i].stateWord, buffers);
	buffers.Clear(m);
	return true;
}

bool StagesQuiet(const GpEngine & gp, const ReverbChain & chain) {
	uint32_t s = chain.effects[1].stateWord;
	for (uint32_t pair = 0; pair < 2; pair++) {
		uint32_t ring = s + CROSSTALK_RING + pair * CROSSTALK_PAIR, filter = s + CROSSTALK_FILTER + pair * CROSSTALK_PAIR;
		for (uint32_t i = 0; i < CROSSTALK_DELAY; i++)
			if (!Small(gp.x[ring + i]) || !Small(gp.x[ring + 12 + i])) return false;
		if (!Small(gp.x[filter]) || !Small(gp.x[filter + 12])) return false;
	}
	return true;
}

bool LinesQuiet(const GpEngine & gp, const std::vector<ScratchLine> & lines) {
	if (lines.empty()) return false;
	for (const ScratchLine & line : lines) {
		if (line.item != 4 || (size_t)line.base + line.size > gp.scratch.size()) return false;
		const uint8_t * bytes = gp.scratch.data() + line.base;
		uint32_t words = line.size / 4, i = 0;
		for (; i + 4 <= words; i += 4) {
			// (word + QUIET) mod 2^24 is at most 2 * QUIET exactly when the word is within QUIET of 0
			uint32_t four[4];
			memcpy(four, bytes + 4 * i, sizeof four);
			Ints v = { (int32_t)four[0], (int32_t)four[1], (int32_t)four[2], (int32_t)four[3] };
			Ints loud = ((v + QUIET) & 0xFFFFFF) > 2 * QUIET;
			if (loud[0] | loud[1] | loud[2] | loud[3]) return false;
		}
		for (; i < words; i++) {
			uint32_t word;
			memcpy(&word, bytes + 4 * i, 4);
			if (!Small(word)) return false;
		}
	}
	return true;
}

}  // namespace jet2audio
