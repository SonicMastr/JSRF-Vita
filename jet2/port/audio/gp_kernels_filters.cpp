// Kernels for the filters: one-pole low passes, the comb filters of the reverb's lines, the early reflections, a peak
// tracker, a 4-tap mix matrix and a short FIR filter.
#include "gp_kernel_alu.h"
#include "gp_kernel_raw.h"
#include "gp_kernels.h"

namespace jet2audio {
namespace {

// y = x[r1] * y0 + x[r0] * y1; the state x[r1] and the output x[r0++] both take it
struct OnePole {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!Unscaled(e)) return false;
		uint32_t * io = Run(e, 0, 0, 1, count);
		uint32_t * state = Run(e, 0, 1, 0, 1);
		if (!io || !state || Overlap(state, 0, io, 1, count)) return false;
		bool saturating = e.reg.r[REG_CODE_SR] & SR_SM;
		uint32_t pole = e.reg.r[REG_CODE_Y0], zero = e.reg.r[REG_CODE_Y1], limited = 0;
		uint32_t y = *state;
		for (uint32_t i = 0; i < count; i++) {
			int64_t a = Multiplied(pole, y, saturating);
			a = Saturate(a + Product(zero, io[i]), saturating, limited);
			y = Out(a, limited);
			io[i] = y;
		}
		*state = y;
		Advance(e, 0, 1, count);
		SetLimit(e, limited);
		instructions += 6ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.r[1]);
		u.a = u.mpy(u.y0, u.x0);
		u.x1 = u.x(u.r[0]);
		u.a = u.mac(u.a, u.y1, u.x1);
		u.storeX(u.r[1], u.limit(u.a));
		u.storeX(u.post(0, 1), u.limit(u.a));
		return 6;
	}
};

// Two low-passed feedback lines of the reverb: states at x[r0] and x[r0+12], delayed outputs at r3+n3 and r4+n4,
// inputs from r1 and r2, outputs to r6 and r7. n3 and n4 step round 0..10.
struct ReverbLines : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.r[0]);
		u.b = u.mpy(u.y0, u.x0);
		u.x1 = u.x(u.at(3, u.offset(3)));
		u.b = u.mac(u.b, u.y1, u.x1);
		u.storeX(u.r[0], u.limit(u.b));
		u.x0 = u.x(u.at(0, 12));
		u.a = u.mpy(u.y0, u.x0);
		u.x1 = u.x(u.at(4, u.offset(4)));
		u.a = u.mac(u.a, u.y1, u.x1);
		u.storeX(u.at(0, 12), u.limit(u.a));
		u.x0 = u.x(u.post(1, 1));
		u.x1 = u.x(u.post(2, 1));
		u.a = u.add(u.a, FromWord(u.x0));
		u.b = u.add(u.b, FromWord(u.x1));
		u.storeX(u.at(3, u.offset(3)), u.limit(u.a));
		u.storeX(u.at(4, u.offset(4)), u.limit(u.b));
		u.y0 = u.x(u.at(5, 4));
		uint32_t instructions = 18;
		if (!(u.y0 & 2)) {  // not adding to the outputs' contents: take the inputs
			u.a = u.clr();
			u.b = u.clr();
			u.a = FromWord(u.x0);
			u.b = FromWord(u.x1);
			instructions += 4;
		}
		u.x0 = u.x(u.r[6]);
		u.x1 = u.x(u.r[7]);
		u.a = u.add(u.a, FromWord(u.x0));
		u.b = u.add(u.b, FromWord(u.x1));
		u.storeX(u.post(6, 1), u.limit(u.a));
		u.storeX(u.post(7, 1), u.limit(u.b));
		// the line position: n3 + 1, back to 0 at 11
		u.a = FromWord(u.n[3]);
		u.a = u.add(u.a, 1LL << 24);
		bool below = u.cmp(u.a, 0xBLL << 24).less();
		instructions += 6 + 4;
		if (!below) {
			u.a = u.clr();
			instructions += 1;
		}
		u.n[3] = u.limit(u.a);
		u.n[4] = u.limit(u.a);
		return instructions + 2;
	}
};

// The early reflections: two outputs of six taps each, scaled up by 2^7
struct EarlyReflections : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x1 = u.x(u.at(1, u.offset(1)));
		u.x0 = u.x(u.post(0, -1));
		u.b = u.mpy(u.x1, u.x0);
		u.x1 = u.x(u.post(1, 1));
		u.x0 = u.x(u.post(0, 1));
		u.a = u.mpy(u.x1, u.x0);
		u.x1 = u.x(u.at(2, u.offset(2)));
		u.b = u.macr(u.b, u.x1, u.y0);
		u.x1 = u.x(u.post(2, 1));
		u.a = u.macr(u.a, u.x1, u.y0);
		u.x1 = u.x(u.post(3, 1));
		u.b = u.macr(u.b, u.y1, u.x1);
		u.a = u.macr(u.a, u.y1, u.x1);
		u.b = u.asl(u.b, 7);
		u.a = u.asl(u.a, 7);
		u.storeX(u.at(4, u.offset(4)), u.limit(u.b));
		u.storeX(u.post(4, 1), u.limit(u.a));
		return 17;
	}
};

// A peak follower: the larger of |x[r4++]| and the state x[r2] is kept there; then a = a + |input| * 1/32.
struct PeakFollower : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.b = FromWord(u.x(u.post(4, 1)));
		u.b = u.abs(u.b);
		u.x0 = u.limit(u.b);
		u.y0 = u.limit(u.a);
		u.a = FromWord(u.limit(u.b));
		u.b = FromWord(u.x(u.r[2]));
		u.max(u.a, u.b);
		u.storeX(u.r[2], u.limit(u.b));
		u.a = FromWord(u.y0);
		u.y0 = 0x040000;
		u.a = u.mac(u.a, u.y0, u.x0);
		return 11;
	}
};

// A 4-tap mix matrix: for each output, four taps x[r0 (+n0)] weighted by x[r2++], into x[r4++]. The outer loop's
// body, with its inner DOR of 4: the inner loop's stacking is done too, as the processor leaves it in the stack.
struct MixMatrixRow {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		uint32_t * g = e.reg.r;
		if (!UnscaledConvergent(e)) return false;
		for (int i = 0; i < 5; i++)
			if (g[REG_CODE_M0 + i] != 0xFFFFFF) return false;
		int32_t step = SignedWord(g[REG_CODE_N0]);
		if (step < -16 || step > 16) return false;
		// row i reads r1 + i + tap * n0 and r3 + tap, and writes r4 + i
		uint32_t r1 = g[REG_CODE_R0 + 1], r3 = g[REG_CODE_R0 + 3], r4 = g[REG_CODE_R0 + 4];
		int32_t span = 3 * step;
		int64_t low = (int64_t)r1 + (span < 0 ? span : 0), high = (int64_t)r1 + (span > 0 ? span : 0) + count;
		if (low < 0 || high >= 0xC00 || r3 + 4 >= 0xC00 || r4 + count >= 0xC00 || r1 + count >= 0xC00) return false;
		bool saturating = g[REG_CODE_SR] & SR_SM;
		uint32_t limited = 0;
		for (uint32_t i = 0; i < count; i++) {
			const uint32_t * in = e.x + r1 + i, * weight = e.x + r3;
			int64_t a = 0;
			for (int tap = 0; tap < 4; tap++)
				a = Rounded(Saturate(a + Product(weight[tap], in[tap * step]), saturating, limited));
			e.x[r4 + i] = Out(a, limited);
		}
		Advance(e, 1, 1, count);
		Advance(e, 4, 1, count);
		SetLimit(e, limited);
		instructions += (4ULL + 4 * 3 + 2) * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		GpEngine & e = u.e;
		uint32_t first = e.reg.pc;  // the body's first word
		u.r[0] = u.r[1];
		u.r[2] = u.r[3];
		u.a = u.clr();
		if constexpr (E) {
			e.Sync();
			e.Push(e.reg.r[REG_CODE_LA], e.reg.r[REG_CODE_LC]);
			e.Push(first + 5, e.reg.r[REG_CODE_SR]);
		}
		for (int tap = 0; tap < 4; tap++) {
			u.x0 = u.x(u.post(0, u.offset(0)));
			u.x1 = u.x(u.post(2, 1));
			u.a = u.macr(u.a, u.x1, u.x0);
		}
		if constexpr (E) {
			uint32_t pc, sr, la, lc;
			e.Pop(pc, sr);
			e.Pop(la, lc);
		}
		u.storeX(u.post(4, 1), u.limit(u.a));
		u.x0 = u.x(u.post(1, 1));
		return 4 + 4 * 3 + 2;
	}
};

// A FIR of the input at r2 with the history in Y: with scaling up (MR bit 3) for the sum, the history shifted by one,
// then the sum, added to x[r3] when the flag word at r5+4 has bit 1, into x[r3++].
struct ShortFir : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		if constexpr (E) u.e.Sync();
		u.e.reg.r[REG_CODE_SR] |= 0x800;  // ori #$8,mr: scaling up
		u.SetModes();
		u.r[0] = u.at(5, 7);
		u.r[4] = u.x(u.at(5, 2));
		u.x0 = u.x(u.post(0, 1));
		u.y1 = u.x(u.post(2, 1));
		// five taps: the first four (the mpy and a rep of 3) load the next x0 and y0 beside them, which the processor
		// reads before it multiplies
		for (int tap = 0; tap < 5; tap++) {
			uint32_t nextX = 0, nextY = 0;
			bool load = tap < 4;
			if (load) {
				nextX = u.x(u.post(0, 1));
				nextY = u.y(u.post(4, 1));
			}
			u.a = tap == 0 ? u.mpy(u.x0, u.y1) : u.mac(u.a, u.y0, u.x0);
			if (load) {
				u.x0 = nextX;
				u.y0 = nextY;
			}
		}
		u.r[4] = u.x(u.at(5, 2));
		u.x0 = u.y(u.at(4, 0));
		u.storeY(u.at(4, 1), u.x0);
		u.x0 = u.y1;
		u.storeY(u.at(4, 0), u.x0);
		u.x0 = u.y(u.at(4, 2));
		u.storeY(u.at(4, 3), u.x0);
		u.x0 = u.limit(u.a);
		u.storeY(u.at(4, 2), u.x0);
		if constexpr (E) u.e.Sync();
		u.e.reg.r[REG_CODE_SR] &= ~0x800u;  // andi #$F7,mr
		u.SetModes();
		u.x1 = u.x(u.at(5, 4));
		uint32_t instructions = 24;
		if (u.x1 & 2) {
			u.x0 = u.x(u.r[3]);
			u.a = u.addKeepingCarry(u.a, FromWord(u.x0));
			instructions += 2;
		}
		u.storeX(u.post(3, 1), u.limit(u.a));
		return instructions;
	}
};

}  // namespace

const Kernel FILTER_KERNELS[] = {
	{ RunLoop<OnePole>, 0xFDE447BC5AC666F2ULL, 6, "one-pole filter" },
	{ RunLoop<ReverbLines>, 0x5287051AC9301829ULL, 37, "reverb lines" },
	{ RunLoop<EarlyReflections>, 0xC7912E6315F725F3ULL, 17, "early reflections" },
	{ RunLoop<PeakFollower>, 0xD167FD2D74819E28ULL, 11, "peak follower" },
	{ RunLoop<MixMatrixRow>, 0x78F0EBC88D756DF7ULL, 10, "4-tap mix matrix" },
	{ RunLoop<ShortFir>, 0x1AA93A0026DE4D2EULL, 27, "short FIR" },
};
const uint32_t FILTER_KERNEL_COUNT = sizeof FILTER_KERNELS / sizeof FILTER_KERNELS[0];

}  // namespace jet2audio
