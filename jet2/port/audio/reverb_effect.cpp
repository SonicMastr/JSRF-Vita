// The I3DL2 reverb natively (reverb_effect.h).
//
// The effect's state holds the addresses of 31 blocks of 16 samples. A list of DMA transfers fills them from the delay
// lines, the frame works on them, and a second list takes 14 of them back into the lines. In the order of the work:
//
//   (moving)    after a change of the listener: the delays and the outputs' gains a step nearer to their new values
//   INPUT       the send at half the rate, as it came out of its line
//   EARLY       four all-pass lines in front; with INPUT added they are the early reflections
//   TANK        the late reverb's four lines, each from two taps (TAPS), turned into each other by MATRIX
//   SUMS        two sums of the input's later taps (DELAYED), which feed all four lines of the tank
//   OUTS        four outputs: early reflections, the tank and the sums' own line (HELD), at their gains
#include "reverb_effect.h"

#include <algorithm>

#include "gp_kernels.h"
#include "word_vectors.h"

namespace jet2audio {
namespace {

constexpr uint64_t CODE_HASH = 0x2524BD7A1036C4A8ULL;
constexpr uint32_t BIN_SAMPLES = 32, BLOCK = BIN_SAMPLES / 2;
constexpr int STEP = 4;                // samples of one vector
constexpr uint32_t EARLY_UP = 7;       // the outputs' gains are 2^7 too small, which the program makes up for

// Two subroutines of the program, by their place in the effect's code. They read nothing but the state and address
// register 5, which holds the state's address, and count on plain addresses (no modifier) in the others.
constexpr uint32_t TAKE_UP_PARAMETERS = 0x184, MOVE_ON = 0x93;
constexpr uint64_t SUBROUTINE_BUDGET = 4000;   // instructions, many times what either takes
constexpr uint32_t ADDRESS_REGISTERS = 8, NO_MODIFIER = 0xFFFFFF;

// The state's words, by their offset.
enum : uint32_t {
	FLAGS = 4, SEND_BIN = 5, OUT_BINS = 7, BLOCK_ADDRESSES = 11,
	TAP_GAINS = 89, SUM_GAIN = 97, FEED_GAIN = 98, FORM = 105,
	SEND_FILTER = 106, DELAYED_FILTERS = 109, TANK_FILTERS = 118, SUM_FILTERS = 130,
	MATRIX = 136, EARLY_GAINS = 143,
	LINES_IN = 189, LINES_OUT = 287,        // the lists: 14 transfers into the lines, 31 out of them
	EARLY_OUT_GAINS = 504, TANK_OUT_GAIN = 508, HELD_OUT_GAIN = 509,
	DELAYS_MOVING = 510,                    // a bit for the group of delays on the move, 0 when they have come
	GAINS_MOVING = 526,                     // counts the frames, negative when the outputs' gains have come
	STATE_WORDS = 554,
};
constexpr uint32_t SET_UP = 1, NEW_PARAMETERS = 4;   // of FLAGS
constexpr uint32_t THE_FORM = 4;         // of two forms of the outputs, the one the game's listeners choose
constexpr uint32_t FILTER_WORDS = 3;     // of a filter: what it holds, and the gains of that and of the next sample

// The blocks, by their place among the 31.
enum : uint32_t {
	INPUT = 0, EARLY = 1, TAPS = 5, DELAYED = 13, EARLY_LATER = 21, TANK = 25, HELD = 29, BLOCKS = 31,
};
// Those of TAPS and DELAYED that go back into the lines once they are worked out.
constexpr uint32_t TANK_TO_LINES = TAPS, SUMS_TO_LINES = 9;

// y = held * the first gain + x * the second, rounded down, which is then held: a low pass.
void Filter(uint32_t * samples, uint32_t count, uint32_t * filter) {
	// the gains' 8 places and the samples' 1 more bring the result to the high half of the sum
	const int64_t heldGain = (int32_t)(filter[1] << 8), newGain = (int32_t)(filter[2] << 8);
	int32_t held = SignedWord(filter[0]);
	for (uint32_t i = 0; i < count; i++) {
		const int64_t sum = heldGain * (2 * held) + newGain * ((int32_t)(samples[i] << 8) >> 7);
		held = std::clamp((int32_t)(sum >> 32), -(int32_t)WORD_SIGN, (int32_t)WORD_SIGN - 1);
		samples[i] = (uint32_t)held & WORD_MASK;
	}
	filter[0] = (uint32_t)held & WORD_MASK;
}

struct Frame {
	uint32_t * x;             // X memory
	uint32_t * state;
	uint32_t * block;         // the 31, one behind the other

	uint32_t * At(uint32_t index) const { return block + index * BLOCK; }
	int32_t Gain(uint32_t word) const { return SignedWord(state[word]); }
	uint32_t * Bin(uint32_t word) const { return x + GpEngine::XIndex(state[word]); }

	void TakeSend(uint32_t (&half)[BLOCK]) const;
	void Early() const;
	void Tank() const;
	void Sums() const;
	void FeedTank() const;
	void Outs() const;
};

// The send, halved and filtered, at half the rate.
void Frame::TakeSend(uint32_t (&half)[BLOCK]) const {
	const uint32_t * const send = Bin(SEND_BIN);
	uint32_t samples[BIN_SAMPLES];
	for (uint32_t i = 0; i < BIN_SAMPLES; i += STEP) StoreWords(samples + i, LoadWords(send + i) >> 1);
	Filter(samples, BIN_SAMPLES, state + SEND_FILTER);
	for (uint32_t i = 0; i < BLOCK; i++) half[i] = samples[2 * i];
}

void Frame::Early() const {
	for (uint32_t line = 0; line < 4; line++) {
		uint32_t * const early = At(EARLY + line);
		const uint32_t * const later = At(EARLY_LATER + line);
		const int32_t gain = Gain(EARLY_GAINS + line);
		for (uint32_t i = 0; i < BLOCK; i += STEP) {
			const Ints sum = Nearest(LoadWords(early + i) + LoadWords(At(INPUT) + i));
			StoreWords(early + i, PlusScaled(sum, LoadWords(later + i), gain));
		}
	}
}

void Frame::Tank() const {
	for (uint32_t line = 0; line < 4; line++) {
		uint32_t * const tank = At(TANK + line);
		const uint32_t * const taps = At(TAPS + 2 * line);
		const int32_t first = Gain(TAP_GAINS + 2 * line), second = Gain(TAP_GAINS + 2 * line + 1);
		for (uint32_t i = 0; i < BLOCK; i += STEP) {
			const Ints sum = Nearest(PlusScaled(LoadWords(tank + i), LoadWords(taps + i), first));
			StoreWords(tank + i, PlusScaled(sum, LoadWords(taps + BLOCK + i), second));
		}
	}
}

// Leaves the sums for the next frames' HELD and, filtered, for the lines, and in DELAYED's first block what the tank
// gets.
void Frame::Sums() const {
	const int32_t sumGain = Gain(SUM_GAIN), feedGain = Gain(FEED_GAIN);
	for (uint32_t i = 0; i < BLOCK; i += STEP) {
		const auto delayed = [&](uint32_t index) { return LoadWords(At(DELAYED + index) + i); };
		Ints left = Nearest(delayed(1) + delayed(2)), right = Nearest(delayed(0) + delayed(3));
		left = Nearest(Nearest(left + delayed(4)) + delayed(7));
		right = Nearest(Nearest(right + delayed(5)) + delayed(6));
		const Ints feed = Nearest(ScaledDown(Nearest(left + right), feedGain));
		left = Nearest(Nearest(ScaledDown(left, sumGain)) + LoadWords(At(HELD) + i));
		right = Nearest(Nearest(ScaledDown(right, sumGain)) + LoadWords(At(HELD + 1) + i));
		StoreWords(At(DELAYED) + i, feed);
		StoreWords(At(HELD) + i, left);
		StoreWords(At(HELD + 1) + i, right);
		StoreWords(At(SUMS_TO_LINES) + i, left);
		StoreWords(At(SUMS_TO_LINES + 1) + i, right);
	}
	for (uint32_t side = 0; side < 2; side++)
		Filter(At(SUMS_TO_LINES + side), BLOCK, state + SUM_FILTERS + side * FILTER_WORDS);
	// these go on along their lines
	for (uint32_t line = 0; line < 3; line++)
		Filter(At(DELAYED + 1 + 2 * line), BLOCK, state + DELAYED_FILTERS + line * FILTER_WORDS);
}

// Each line of the tank gets all four, by a row of the matrix, and the sums. A row is the one before it moved by a word.
void Frame::FeedTank() const {
	for (uint32_t line = 0; line < 4; line++) {
		const uint32_t row = MATRIX + 3 - line;
		const int32_t gains[4] = { Gain(row), Gain(row + 1), Gain(row + 2), Gain(row + 3) };
		uint32_t * const to = At(TANK_TO_LINES + line);
		for (uint32_t i = 0; i < BLOCK; i += STEP) {
			Ints sum = { 0, 0, 0, 0 };
			for (uint32_t from = 0; from < 4; from++) sum = PlusScaled(sum, LoadWords(At(TANK + from) + i), gains[from]);
			StoreWords(to + i, Nearest(sum) + LoadWords(At(DELAYED) + i));
		}
		Filter(to, BLOCK, state + TANK_FILTERS + line * FILTER_WORDS);
	}
}

// Adds the four outputs to their bins, each sample twice.
void Frame::Outs() const {
	const int32_t tankGain = Gain(TANK_OUT_GAIN), heldGain = Gain(HELD_OUT_GAIN) >> 1;
	for (uint32_t out = 0; out < 4; out++) {
		const int32_t earlyGain = Gain(EARLY_OUT_GAINS + out);
		const uint32_t * const early = At(EARLY + out), * const tank = At(TANK + out), * const held = At(HELD + out / 2);
		uint32_t * const bin = Bin(OUT_BINS + out);
		for (uint32_t i = 0; i < BLOCK; i += STEP) {
			const Ints first = LoadWords(early + i), second = LoadWords(tank + i);
			// the first product is not rounded before the second is added
			const Ints below = LeftOver(first, earlyGain) + LeftOver(second, tankGain);
			const Ints word = ScaledDown(first, earlyGain) + ScaledDown(second, tankGain) + (below >> 23);
			const Ints sum = PlusScaled(RoundedToEven(word, below & BELOW_A_WORD), LoadWords(held + i), heldGain);
			const Ints sample = Nearest(sum << EARLY_UP);
			const Ints low = __builtin_shufflevector(sample, sample, 0, 0, 1, 1);
			const Ints high = __builtin_shufflevector(sample, sample, 2, 2, 3, 3);
			StoreWords(bin + 2 * i, LoadWords(bin + 2 * i) + low);
			StoreWords(bin + 2 * i + STEP, LoadWords(bin + 2 * i + STEP) + high);
		}
	}
}

bool RunSubroutine(GpEngine & gp, uint32_t at, uint32_t state) {
	gp.reg.r[REG_CODE_R0 + 5] = state;
	for (uint32_t i = 0; i < ADDRESS_REGISTERS; i++) gp.reg.r[REG_CODE_M0 + i] = NO_MODIFIER;
	return gp.Call(at, SUBROUTINE_BUDGET);
}

// A bin of the mix, whole.
bool IsBin(uint32_t address) {
	return address >= GpEngine::BINS_SEEN && address < GpEngine::XSIZE && address % BIN_SAMPLES == 0;
}

}  // namespace

bool ReverbEffectKnown(const GpEngine & gp, uint32_t codeAt, uint32_t codeWords, uint32_t state) {
	if (codeAt >= GpEngine::PSIZE || codeWords > GpEngine::PSIZE - codeAt) return false;
	if (BodyHash(gp.p + codeAt, codeWords) != CODE_HASH) return false;
	if (state >= GpEngine::BINS_SEEN - STATE_WORDS) return false;
	const uint32_t * const words = gp.x + state;
	if (!IsBin(words[SEND_BIN])) return false;
	for (uint32_t out = 0; out < 4; out++)
		if (!IsBin(words[OUT_BINS + out]) || words[OUT_BINS + out] == words[SEND_BIN]) return false;
	const uint32_t first = words[BLOCK_ADDRESSES];
	if (first < state + STATE_WORDS || first + BLOCKS * BLOCK > GpEngine::BINS_SEEN) return false;
	for (uint32_t index = 0; index < BLOCKS; index++)
		if (words[BLOCK_ADDRESSES + index] != first + index * BLOCK) return false;
	return true;
}

bool ReverbEffectRuns(const GpEngine & gp, uint32_t state) {
	// any scaling, saturation or rounding mode would make other results
	if (gp.reg.r[REG_CODE_SR] & (SR_S | SR_SM | SR_RM)) return false;
	return (gp.x[state + FLAGS] & SET_UP) && gp.x[state + FORM] == THE_FORM;
}

bool RunReverbEffect(GpEngine & gp, uint32_t codeAt, uint32_t state) {
	uint32_t * const words = gp.x + state;
	if (words[FLAGS] & NEW_PARAMETERS) {
		words[FLAGS] &= ~NEW_PARAMETERS;
		if (!RunSubroutine(gp, codeAt + TAKE_UP_PARAMETERS, state)) return false;
	}
	const Frame frame = { gp.x, words, gp.x + words[BLOCK_ADDRESSES] };
	gp.RunList(state + LINES_OUT);
	uint32_t send[BLOCK];
	frame.TakeSend(send);
	// this fades the blocks of the delays on the move, so it comes before anything uses them
	const bool moving = words[DELAYS_MOVING] != 0 || !(words[GAINS_MOVING] & WORD_SIGN);
	if (moving && !RunSubroutine(gp, codeAt + MOVE_ON, state)) return false;
	frame.Early();
	frame.Tank();
	frame.Sums();
	frame.FeedTank();
	frame.Outs();
	memcpy(frame.At(INPUT), send, sizeof send);
	gp.RunList(state + LINES_IN);
	return true;
}

}  // namespace jet2audio
