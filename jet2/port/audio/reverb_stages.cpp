// The stages after the reverb, natively, and the reverb's silence (reverb_stages.h).
//
// The arithmetic is the DSP56300's: a 24-bit word is a signed fraction, a product is doubled into a 56-bit accumulator
// whose high word (bits 47..24) is what a store writes, saturated when the value does not fit (truncation, toward minus
// infinity). Saturation mode, which effects 1 and 6-9 turn on, also saturates every result to 48 bits.
#include "reverb_stages.h"

#include <string.h>

#include <algorithm>

#include "reverb_effect.h"
#include "word_vectors.h"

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
	uint32_t * Block(uint32_t address) { return x + GpEngine::XIndex(address); }
};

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

int32_t NearestSigned(int32_t value) { return std::clamp(value, -(int32_t)WORD_SIGN, (int32_t)WORD_SIGN - 1); }

// first * a + second * b, rounded down to a word, in saturation mode. The gains come moved up by 8 places, and with one
// more for a product's point the word is the high half of the sum.
int32_t Blend(int32_t first, int32_t a, int32_t second, int32_t b) {
	constexpr int64_t ONE = 1LL << 55, LOWEST_BIT = 1LL << 8;   // of an accumulator, moved up by the 8 places
	int64_t product = (int64_t)first * (2 * a);
	if (product == ONE) product -= LOWEST_BIT;   // -1 times -1: the largest value below 1
	return NearestSigned((int32_t)((product + (int64_t)second * (2 * b)) >> 32));
}

// One pair of the crosstalk: each output gets its input and the other's past, delayed and filtered. The image keeps the
// first coefficient in y0 and then loads the stage's flag word into y0 for the rest of the frame; so do we.
void CrosstalkPair(Memory & m, uint32_t s, uint32_t pair, uint32_t indexWord, bool add, Buffers & buffers) {
	const uint32_t outAt1 = m.At(s + CROSSTALK_OUT + 2 * pair), outAt2 = m.At(s + CROSSTALK_OUT + 2 * pair + 1);
	buffers.Wrote(outAt1);
	buffers.Wrote(outAt2);
	const uint32_t * const in1 = m.Block(m.At(s + CROSSTALK_IN + 2 * pair));
	const uint32_t * const in2 = m.Block(m.At(s + CROSSTALK_IN + 2 * pair + 1));
	uint32_t * const out1 = m.Block(outAt1), * const out2 = m.Block(outAt2);
	uint32_t * const ring1 = m.x + s + CROSSTALK_RING + pair * CROSSTALK_PAIR, * const ring2 = ring1 + 12;
	uint32_t * const filter = m.x + s + CROSSTALK_FILTER + pair * CROSSTALK_PAIR;
	int32_t held1 = SignedWord(filter[0]), held2 = SignedWord(filter[12]);
	int32_t coefficient = (int32_t)(m.At(s + CROSSTALK_C0) << 8);
	const int32_t flags = (int32_t)(m.At(s + SETUP) << 8), feedback = (int32_t)(m.At(s + CROSSTALK_C1) << 8);
	uint32_t index = m.At(s + indexWord);
	for (uint32_t i = 0; i < FRAME; i++) {
		held1 = Blend(coefficient, held1, feedback, SignedWord(ring1[index]));
		held2 = Blend(coefficient, held2, feedback, SignedWord(ring2[index]));
		coefficient = flags;
		const int32_t first = SignedWord(in1[i]), second = SignedWord(in2[i]);
		const int32_t a = NearestSigned(held2 + first), b = NearestSigned(held1 + second);
		ring1[index] = (uint32_t)a & WORD_MASK;
		ring2[index] = (uint32_t)b & WORD_MASK;
		// without `add` the crosstalk is passed by
		out1[i] = (uint32_t)NearestSigned((add ? a : first) + SignedWord(out1[i])) & WORD_MASK;
		out2[i] = (uint32_t)NearestSigned((add ? b : second) + SignedWord(out2[i])) & WORD_MASK;
		index = index + 1 < CROSSTALK_DELAY ? index + 1 : 0;
	}
	filter[0] = (uint32_t)held1 & WORD_MASK;
	filter[12] = (uint32_t)held2 & WORD_MASK;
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
	const uint32_t count = m.At(s + SPLIT_COUNT);
	const uint32_t * const source = m.Block(m.At(s + SPLIT_SOURCE));
	for (uint32_t k = 0; k < count && k < SPLIT_TARGETS_MOST; k++) {
		const uint32_t targetAt = m.At(s + SPLIT_TARGETS + k);
		const int32_t gain = SignedWord(m.At(s + SPLIT_GAINS + k));
		buffers.Wrote(targetAt);
		uint32_t * const target = m.Block(targetAt);
		for (uint32_t i = 0; i < FRAME; i += 4) {
			Ints part = ScaledDown(LoadWords(source + i), gain);
			if (add) part += LoadWords(target + i);
			StoreWords(target + i, part);
		}
	}
}

// A word and the 23 bits below it, kept to what fits in 48 bits of an accumulator (whose lowest bit, which only the
// highest of them has, never makes a difference to the sum of two: a product has none).
struct Wide {
	Ints word, below;
	Wide Saturated() const {
		const Ints over = word > BELOW_A_WORD, under = word < ~BELOW_A_WORD;
		return { Nearest(word), (below | (over & BELOW_A_WORD)) & ~under };
	}
	Wide operator+(const Wide & other) const {
		const Ints sum = below + other.below;
		return { word + other.word + (sum >> 23), sum & BELOW_A_WORD };
	}
};
Wide Scaled(Ints value, int32_t gain) { return Wide{ ScaledDown(value, gain), LeftOver(value, gain) }.Saturated(); }

// Two sources, with one gain, added to a target, in saturation mode.
void Mix(Memory & m, uint32_t s, Buffers & buffers) {
	const uint32_t targetAt = m.At(s + MIX_TARGET);
	const int32_t gain = SignedWord(m.At(s + MIX_GAIN));
	buffers.Wrote(targetAt);
	const uint32_t * const first = m.Block(m.At(s + MIX_A)), * const second = m.Block(m.At(s + MIX_B));
	uint32_t * const target = m.Block(targetAt);
	for (uint32_t i = 0; i < FRAME; i += 4) {
		const Wide held = { LoadWords(target + i), Ints{ 0, 0, 0, 0 } };
		const Wide sum = (held + Scaled(LoadWords(first + i), gain)).Saturated() + Scaled(LoadWords(second + i), gain);
		StoreWords(target + i, sum.word);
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

bool StagesInPlace(const GpEngine & gp, const ReverbChain & chain) {
	uint32_t blocks[8 + 4 * (1 + SPLIT_TARGETS_MOST) + 4 * 3], count = 0;
	const auto note = [&](int effect, uint32_t word) { blocks[count++] = gp.x[chain.effects[effect].stateWord + word]; };
	for (uint32_t i = 0; i < 4; i++) note(1, CROSSTALK_IN + i), note(1, CROSSTALK_OUT + i);
	for (int effect = 2; effect <= 5; effect++) {
		note(effect, SPLIT_SOURCE);
		const uint32_t targets = gp.x[chain.effects[effect].stateWord + SPLIT_COUNT];
		for (uint32_t k = 0; k < targets && k < SPLIT_TARGETS_MOST; k++) note(effect, SPLIT_TARGETS + k);
	}
	for (int effect = 6; effect <= 9; effect++) note(effect, MIX_A), note(effect, MIX_B), note(effect, MIX_TARGET);
	for (uint32_t i = 0; i < count; i++) {
		if (blocks[i] > GpEngine::XSIZE - FRAME) return false;
		blocks[i] = GpEngine::XIndex(blocks[i]);
		// the bins' second address ends where other memory goes on
		if (blocks[i] < BINS_AT && blocks[i] + FRAME > GpEngine::BINS_SEEN) return false;
		for (uint32_t k = 0; k < i; k++)
			if (blocks[i] != blocks[k] && blocks[i] - blocks[k] + FRAME - 1 < 2 * FRAME - 1) return false;
	}
	return true;
}

bool ProgramSettled(const GpEngine & gp, const ReverbChain & chain) {
	for (int i = 0; i < ReverbChain::EFFECTS; i++)
		if (!(gp.x[chain.effects[i].stateWord + SETUP] & 1)) return false;
	return !(gp.reg.r[REG_CODE_SR] & 0xC00);  // the scaling bits, which would change what a store writes
}

bool ParametersWait(const GpEngine & gp, const ReverbChain & chain) {
	return gp.x[chain.effects[0].stateWord + SETUP] & 4;   // the host's CommitListener sets the bit
}

bool RunReverbAlone(GpEngine & gp, const ReverbChain & chain, bool known, uint64_t budget,
	std::vector<ScratchLine> & lines) {
	gp.interrupts &= ~GpEngine::DMA_FINISHED;
	gp.lineRecord = &lines;
	bool ran = true;
	const uint32_t state = chain.effects[0].stateWord;
	if (known && ReverbEffectRuns(gp, state)) ran = RunReverbEffect(gp, PROGRAM, state);
	else ran = gp.CallRange(PROGRAM, chain.effects[1].codeAt, budget);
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
