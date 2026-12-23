// What the fast loops of the busiest kernels use: they run all but the last iteration on raw pointers into X and Y,
// when the state is the common one (linear addressing, no scaling, runs inside plain memory). Only memory, the
// address registers and the sticky limit bit matter after them: the exact last iteration (gp_kernel_alu.h) writes
// every other register and the condition codes.
#pragma once
#include "gp_engine.h"

namespace jet2audio {

// No scaling: an accumulator moves out as bits 24-47, saturated when it does not fit 48 bits.
inline bool Unscaled(const GpEngine & e) { return (e.reg.r[REG_CODE_SR] & SR_S) == 0; }
// ...and rounding is convergent.
inline bool UnscaledConvergent(const GpEngine & e) { return (e.reg.r[REG_CODE_SR] & (SR_S | SR_RM)) == 0; }

// A run of `count` words from address register `reg` with step `stride`: a pointer p with p[i * stride] the i-th
// word, or nullptr when the register is not linear or the run leaves one stretch of plain memory.
inline uint32_t * Run(GpEngine & e, int space, int reg, int32_t stride, uint32_t count) {
	if (e.reg.r[REG_CODE_M0 + reg] != 0xFFFFFF) return nullptr;
	int64_t start = e.reg.r[REG_CODE_R0 + reg];
	int64_t end = start + (int64_t)stride * (int64_t)(count - 1);
	int64_t low = start < end ? start : end, high = start < end ? end : start;
	if (space == 1) return low >= 0 && high < GpEngine::YSIZE ? e.y + start : nullptr;
	if (low >= 0 && high < 0xC00) return e.x + start;
	if (low >= 0xC00 && high < 0x1000) return e.x + start + 0x800;  // the mix bins' other address
	if (low >= 0x1000 && high < GpEngine::XSIZE) return e.x + start;
	return nullptr;
}

// Moves address register `reg` past a run.
inline void Advance(GpEngine & e, int reg, int32_t stride, uint32_t count) {
	uint32_t & r = e.reg.r[REG_CODE_R0 + reg];
	r = (uint32_t)(r + stride * (int32_t)count) & 0xFFFFFF;
}

// Whether two runs share a word.
inline bool Overlap(const uint32_t * a, int32_t aStride, const uint32_t * b, int32_t bStride, uint32_t count) {
	const uint32_t * aEnd = a + aStride * (int32_t)(count - 1), * bEnd = b + bStride * (int32_t)(count - 1);
	const uint32_t * aLow = a < aEnd ? a : aEnd, * aHigh = a < aEnd ? aEnd : a;
	const uint32_t * bLow = b < bEnd ? b : bEnd, * bHigh = b < bEnd ? bEnd : b;
	return aLow <= bHigh && bLow <= aHigh;
}

// A sum of words as it leaves an accumulator: saturated to 24 bits.
inline uint32_t Word(int32_t v, uint32_t & limited) {
	if (v > 0x7FFFFF) { limited = 1; return 0x7FFFFF; }
	if (v < -0x800000) { limited = 1; return 0x800000; }
	return (uint32_t)v & 0xFFFFFF;
}

// An accumulator moved out without scaling.
inline uint32_t Out(int64_t a, uint32_t & limited) {
	if (FitsIn48(a)) return MiddleWord(a);
	limited = 1;
	return NearestWord(a);
}

// A sum or product in saturation mode or not: kept in 48 bits when saturating.
inline int64_t Saturate(int64_t v, bool saturating, uint32_t & limited) {
	if (!saturating || FitsIn48(v)) return v;
	limited = 1;
	return Nearest48(v);
}

// mpy's product: saturation mode keeps -1 x -1 in 48 bits, without the limit bit.
inline int64_t Multiplied(uint32_t s1, uint32_t s2, bool saturating) {
	const int64_t product = Product(s1, s2);
	return saturating && !FitsIn48(product) ? Nearest48(product) : product;
}

// Convergent rounding to A1.
inline int64_t Rounded(int64_t v) {
	v += 0x800000;
	if ((v & 0xFFFFFF) == 0) v &= ~(int64_t)0x1000000;
	return v & ~(int64_t)0xFFFFFF;
}

inline void SetLimit(GpEngine & e, uint32_t limited) {
	if (limited) e.reg.r[REG_CODE_SR] |= SR_L;
}

}  // namespace jet2audio
