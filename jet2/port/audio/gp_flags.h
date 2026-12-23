// The results of the data ALU and what they leave in the condition codes. V, C and the sticky L are written at once.
// E, U, N and Z follow from the result alone, and the programs rarely look at them, so the result is only noted here
// and GpEngine::Sync works them out when something does.
//
// Everything that computes in an accumulator goes through these functions: the handlers of the single instructions
// (gp_alu.cpp, gp_ops.cpp) and the last turn of the native loops (gp_kernel_alu.h).
#pragma once
#include "gp_engine.h"

namespace jet2audio {

inline uint32_t & Status(GpEngine & e) { return e.reg.r[REG_CODE_SR]; }

inline void SetCarry(GpEngine & e, bool carry) {
	uint32_t & sr = Status(e);
	sr = (sr & ~SR_C) | (carry ? SR_C : 0);
}

// The codes of a result. C stays as it is.
inline void SetFlags(GpEngine & e, int64_t result, bool overflow = false) {
	uint32_t & sr = Status(e);
	sr = overflow ? sr | SR_V | SR_L : sr & ~SR_V;
	e.reg.flagValue = result;
	e.reg.flagPending = true;
}

// A sum as the accumulator takes it: its low 56 bits, or in saturation mode the nearest value of 48. V says that
// something was lost.
inline int64_t Settle(GpEngine & e, int64_t sum) {
	const bool saturate = (Status(e) & SR_SM) && !FitsIn48(sum);
	const int64_t result = saturate ? Nearest48(sum) : Signed56(sum);
	SetFlags(e, result, result != sum);
	return result;
}

// What a sum or a difference carries out of its highest bit, from that bit of the operands and the result: a full
// adder's rule, so it holds with a carry in too.
inline bool CarryOut(int64_t d, int64_t s, int64_t sum) { return ((d & s) | ((d | s) & ~sum)) >> 55 & 1; }
inline bool BorrowOut(int64_t d, int64_t s, int64_t difference) {
	return ((~d & s) | ((~d | s) & difference)) >> 55 & 1;
}

inline int64_t Add(GpEngine & e, int64_t d, int64_t s, uint32_t carryIn = 0) {
	const int64_t sum = d + s + carryIn;
	SetCarry(e, CarryOut(d, s, sum));
	return Settle(e, sum);
}

inline int64_t Subtract(GpEngine & e, int64_t d, int64_t s, uint32_t borrowIn = 0) {
	const int64_t difference = d - s - borrowIn;
	SetCarry(e, BorrowOut(d, s, difference));
	return Settle(e, difference);
}

// abs: a negation of its operand when that is negative, and C is not changed.
inline int64_t Absolute(GpEngine & e, int64_t value) {
	if (value < 0) return Settle(e, -value);
	SetFlags(e, value);
	return value;
}

// mpy's result. Only -1 x -1 needs more than 48 bits, and then too V is clear.
inline int64_t ProductResult(GpEngine & e, int64_t product) {
	if ((Status(e) & SR_SM) && !FitsIn48(product)) product = Nearest48(product);
	SetFlags(e, product);
	return product;
}

// mac's, which is a sum that leaves C alone.
inline int64_t Accumulated(GpEngine & e, int64_t accumulator, int64_t product) { return Settle(e, accumulator + product); }

// The rounding of mpyr and macr, after either: V keeps what the step before it said.
inline int64_t RoundedResult(GpEngine & e, int64_t accumulator) {
	const int64_t result = e.Round(accumulator);
	SetFlags(e, result, (Status(e) & SR_V) != 0);
	return result;
}

// asl and asr of an accumulator by up to 56 places (a longer shift is one by 56). C is the last bit that left.
inline int64_t Shifted(GpEngine & e, int64_t value, int places, bool left) {
	if (places > 56) places = 56;
	int64_t result = value;
	bool carry = false, overflow = false;
	if (places != 0 && left) {
		result = Signed56((int64_t)((uint64_t)value << places));
		carry = value >> (56 - places) & 1;
		// lost bits: the way back leads to another number. Jet2's interpreter sees none in a shift by all 56 places,
		// and the results are to be its
		overflow = places < 56 && result >> places != value;
	} else if (places != 0) {
		result = value >> places;
		carry = value >> (places - 1) & 1;
	}
	SetFlags(e, result, overflow);
	SetCarry(e, carry);
	return result;
}

// A logical operation's result, which replaces A1: N and Z are the word's, V is clear, E and U stay as they were.
inline void SetMiddleWord(GpEngine & e, int64_t & accumulator, uint32_t word) {
	accumulator = WithMiddleWord(accumulator, word);
	e.Sync();
	uint32_t & sr = Status(e);
	sr &= ~(SR_N | SR_Z | SR_V);
	if (word == 0) sr |= SR_Z;
	if (word & WORD_SIGN) sr |= SR_N;
}

}  // namespace jet2audio
