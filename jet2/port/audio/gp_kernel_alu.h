// The data ALU and address unit as the native loops use them. A kernel runs every iteration of its loop but the last
// with EXACT false: only the values and the sticky limit bit are computed. The last iteration runs with EXACT true,
// through the same functions the interpreter-exact handlers use, and leaves the condition codes as the processor
// would. So each kernel body is written once.
#pragma once
#include "gp_engine.h"
#include "gp_flags.h"

namespace jet2audio {

// A compare's result and overflow, for the conditions the loops branch on.
struct Compared {
	int64_t value;
	bool overflow;
	bool less() const { return (value < 0) != overflow; }           // lt: n ^ v
	bool lessOrEqual() const { return value == 0 || less(); }      // le: z || (n ^ v)
	bool greaterOrEqual() const { return !less(); }                // ge
};

// The registers the loops use, held in the kernel while it runs so that the compiler can keep them in host registers
// (stores into the processor's memory would otherwise force it to reload them).
template <bool EXACT>
class KernelAlu {
public:
	GpEngine & e;
	uint32_t x0, x1, y0, y1;
	uint32_t r[8], n[8], m[8];
	int64_t a, b;

	explicit KernelAlu(GpEngine & engine) : e(engine) {
		const uint32_t * g = e.reg.r;
		x0 = g[REG_CODE_X0], x1 = g[REG_CODE_X1], y0 = g[REG_CODE_Y0], y1 = g[REG_CODE_Y1];
		for (int i = 0; i < 8; i++) r[i] = g[REG_CODE_R0 + i], n[i] = g[REG_CODE_N0 + i], m[i] = g[REG_CODE_M0 + i];
		a = e.reg.acc[0], b = e.reg.acc[1];
		SetModes();
	}

	// After a kernel changes the status register's mode bits.
	void SetModes() {
		const uint32_t sr = Status(e);
		pointShift_ = PointShift(sr);
		saturate_ = (sr & SR_SM) != 0;
		roundToEven_ = (sr & SR_RM) == 0;
	}

	// Gives the registers back, with the sticky limit bit collected while not exact.
	void Finish() {
		uint32_t * g = e.reg.r;
		g[REG_CODE_X0] = x0, g[REG_CODE_X1] = x1, g[REG_CODE_Y0] = y0, g[REG_CODE_Y1] = y1;
		for (int i = 0; i < 8; i++) g[REG_CODE_R0 + i] = r[i], g[REG_CODE_N0 + i] = n[i];
		e.reg.acc[0] = a, e.reg.acc[1] = b;
		if (limited_) Status(e) |= SR_L;
	}

	// ---------------- arithmetic (56 bits, sign-extended) ----------------
	int64_t add(int64_t d, int64_t s) {
		if constexpr (EXACT) return Add(e, d, s);
		else return Bounded(d + s);
	}
	// An add that an iteration may skip, in a loop with no other operation on the carry: an earlier iteration's
	// carry can then be the one that stays, so it is kept in every iteration.
	int64_t addKeepingCarry(int64_t d, int64_t s) {
		if constexpr (EXACT) return add(d, s);
		else {
			SetCarry(e, CarryOut(d, s, d + s));
			return Bounded(d + s);
		}
	}
	int64_t sub(int64_t d, int64_t s) {
		if constexpr (EXACT) return Subtract(e, d, s);
		else return Bounded(d - s);
	}
	Compared cmp(int64_t d, int64_t s) {
		if constexpr (EXACT) {
			const int64_t difference = Subtract(e, d, s);
			return { difference, (Status(e) & SR_V) != 0 };
		} else {
			bool before = limited_;
			limited_ = false;
			int64_t v = Bounded(d - s);
			Compared result{ v, limited_ };
			limited_ |= before;
			return result;
		}
	}
	int64_t mpy(uint32_t s1, uint32_t s2) {
		const int64_t product = Product(s1, s2);
		if constexpr (EXACT) return ProductResult(e, product);
		else return saturate_ && !FitsIn48(product) ? Nearest48(product) : product;
	}
	int64_t mac(int64_t d, uint32_t s1, uint32_t s2) {
		if constexpr (EXACT) return Accumulated(e, d, Product(s1, s2));
		else return Bounded(d + Product(s1, s2));
	}
	int64_t macr(int64_t d, uint32_t s1, uint32_t s2) {
		if constexpr (EXACT) return RoundedResult(e, Accumulated(e, d, Product(s1, s2)));
		else return Rounded(Bounded(d + Product(s1, s2)));
	}
	int64_t clr() {
		if constexpr (EXACT) SetFlags(e, 0);
		return 0;
	}
	int64_t abs(int64_t d) {
		if constexpr (EXACT) return Absolute(e, d);
		else return d < 0 ? Bounded(-d) : d;
	}
	// max a,b: b becomes a when a is not less. The carry says that it did.
	void max(int64_t from, int64_t & to) {
		const bool taken = from >= to;
		if (taken) to = from;
		if constexpr (EXACT) SetCarry(e, taken);
	}
	int64_t asr(int64_t d, int count) {
		if constexpr (EXACT) return Shifted(e, d, count, false);
		else return d >> count;
	}
	int64_t asl(int64_t d, int count) {  // count below 56
		if constexpr (EXACT) return Shifted(e, d, count, true);
		else {
			const int64_t result = Signed56((int64_t)((uint64_t)d << count));
			limited_ |= result >> count != d;   // bits were lost
			return result;
		}
	}

	// An accumulator moved out as a word: scaled and saturated.
	uint32_t limit(int64_t a) {
		if constexpr (EXACT) return e.MoveOut(a);
		else {
			const int64_t value = Scaled(a, pointShift_);
			if (FitsIn48(value)) return MiddleWord(value);
			limited_ = true;
			return NearestWord(value);
		}
	}

	// ---------------- addressing ----------------
	// Address register i, then moved on by delta under its modifier.
	uint32_t post(int i, int32_t delta) {
		uint32_t address = r[i];
		r[i] = at(i, delta);
		return address;
	}
	// The address r[i] + delta under its modifier, r[i] unchanged.
	uint32_t at(int i, int32_t delta) {
		if (m[i] == WORD_MASK) return (r[i] + delta) & WORD_MASK;   // linear
		return e.Moved(i, r[i], delta);
	}
	int32_t offset(int i) const { return SignedWord(n[i]); }  // Nn as a signed step

	// ---------------- memory ----------------
	uint32_t x(uint32_t address) { return e.Load(0, address); }
	uint32_t y(uint32_t address) { return e.Load(1, address); }
	void storeX(uint32_t address, uint32_t v) { e.Store(0, address, v); }
	void storeY(uint32_t address, uint32_t v) { e.Store(1, address, v); }

private:
	// A sum as Settle (gp_flags.h) leaves it, with only the limit bit noted.
	int64_t Bounded(int64_t sum) {
		const int64_t result = saturate_ && !FitsIn48(sum) ? Nearest48(sum) : Signed56(sum);
		limited_ |= result != sum;
		return result;
	}
	int64_t Rounded(int64_t value) const {
		return Signed56(RoundTo(1LL << (24 + pointShift_), value, roundToEven_));
	}

	int pointShift_ = 0;
	bool saturate_ = false, roundToEven_ = true, limited_ = false;
};

// A body without a fast loop. One with one says so by its own Fast: it runs `count` iterations and returns true, or
// does nothing and returns false.
struct NoFast {
	static bool Fast(GpEngine &, uint32_t, uint64_t &) { return false; }
};

// Runs a loop body `count` times (count >= 1). Body::Step runs one iteration and returns the instructions the
// processor would have executed for it. For bodies that stack the loop counter, it is 1 in the last iteration, as the
// processor keeps it.
template <class Body>
void RunLoop(GpEngine & e, uint32_t count) {
	uint64_t instructions = 0;
	if (count > 1 && !Body::Fast(e, count - 1, instructions)) {
		KernelAlu<false> values(e);
		for (uint32_t i = 0; i + 1 < count; i++) instructions += Body::Step(values);
		values.Finish();
	}
	e.reg.r[REG_CODE_LC] = 1;
	KernelAlu<true> exact(e);
	instructions += Body::Step(exact);
	exact.Finish();
	e.executed += instructions;
	e.kernelSkipped += instructions;
}

}  // namespace jet2audio
