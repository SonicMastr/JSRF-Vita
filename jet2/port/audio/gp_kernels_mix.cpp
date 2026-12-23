// Kernels for the mixing loops: copies, sums and scaled sums of blocks of samples. Notation in the comments:
// x[r0++] is X memory at r0, r0 then moved on; "a = x0" loads a word into an accumulator; "x0 = a" moves it out,
// scaled and saturated.
#include "gp_kernel_alu.h"
#include "gp_kernel_raw.h"
#include "gp_kernels.h"

namespace jet2audio {
namespace {

// x[r1++] += x[r0++], saturating
struct AddInPlace {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!Unscaled(e)) return false;
		const uint32_t * in = Run(e, 0, 0, 1, count);
		uint32_t * out = Run(e, 0, 1, 1, count);
		if (!in || !out) return false;
		uint32_t limited = 0;
		for (uint32_t i = 0; i < count; i++) out[i] = Word(SignedWord(out[i]) + SignedWord(in[i]), limited);
		Advance(e, 0, 1, count);
		Advance(e, 1, 1, count);
		SetLimit(e, limited);
		instructions += 4ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.post(0, 1));
		u.a = FromWord(u.x(u.r[1]));
		u.a = u.add(u.a, FromWord(u.x0));
		u.storeX(u.post(1, 1), u.limit(u.a));
		return 4;
	}
};

// x[r1++] += x[r0++] * x0, rounded
struct ScaleAddInPlace {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!UnscaledConvergent(e)) return false;
		const uint32_t * in = Run(e, 0, 0, 1, count);
		uint32_t * out = Run(e, 0, 1, 1, count);
		if (!in || !out) return false;
		bool saturating = e.reg.r[REG_CODE_SR] & SR_SM;
		uint32_t gain = e.reg.r[REG_CODE_X0], limited = 0;
		for (uint32_t i = 0; i < count; i++) {
			uint32_t sample = in[i];
			int64_t sum = Saturate(FromWord(out[i]) + Product(sample, gain), saturating, limited);
			out[i] = Out(Rounded(sum), limited);
		}
		Advance(e, 0, 1, count);
		Advance(e, 1, 1, count);
		SetLimit(e, limited);
		instructions += 4ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x1 = u.x(u.post(0, 1));
		u.a = FromWord(u.x(u.r[1]));
		u.a = u.macr(u.a, u.x1, u.x0);
		u.storeX(u.post(1, 1), u.limit(u.a));
		return 4;
	}
};

// x[r0++] *= x0
struct ScaleInPlace {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!Unscaled(e)) return false;
		uint32_t * io = Run(e, 0, 0, 1, count);
		if (!io) return false;
		bool saturating = e.reg.r[REG_CODE_SR] & SR_SM;
		uint32_t gain = e.reg.r[REG_CODE_X0], limited = 0;
		for (uint32_t i = 0; i < count; i++) io[i] = Out(Multiplied(io[i], gain, saturating), limited);
		Advance(e, 0, 1, count);
		SetLimit(e, limited);
		instructions += 3ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x1 = u.x(u.r[0]);
		u.a = u.mpy(u.x1, u.x0);
		u.storeX(u.post(0, 1), u.limit(u.a));
		return 3;
	}
};

// x[r2++] = x[r0++] + x[r1++], saturating
struct AddBlocks {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!Unscaled(e)) return false;
		const uint32_t * in0 = Run(e, 0, 0, 1, count), * in1 = Run(e, 0, 1, 1, count);
		uint32_t * out = Run(e, 0, 2, 1, count);
		if (!in0 || !in1 || !out) return false;
		uint32_t limited = 0;
		for (uint32_t i = 0; i < count; i++) {
			int32_t a = SignedWord(in0[i]);
			out[i] = Word(a + SignedWord(in1[i]), limited);
		}
		Advance(e, 0, 1, count);
		Advance(e, 1, 1, count);
		Advance(e, 2, 1, count);
		SetLimit(e, limited);
		instructions += 4ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.post(0, 1));
		u.a = FromWord(u.x(u.post(1, 1)));
		u.a = u.add(u.a, FromWord(u.x0));
		u.storeX(u.post(2, 1), u.limit(u.a));
		return 4;
	}
};

// x[r1++] = x[r1++] = x[r0++] (a block doubled, each sample twice)
struct CopyTwice {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		const uint32_t * in = Run(e, 0, 0, 1, count);
		uint32_t * out = Run(e, 0, 1, 1, 2 * count);
		if (!in || !out) return false;
		for (uint32_t i = 0; i < count; i++) out[2 * i] = out[2 * i + 1] = in[i];
		Advance(e, 0, 1, count);
		Advance(e, 1, 1, 2 * count);
		instructions += 3ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.post(0, 1));
		u.storeX(u.post(1, 1), u.x0);
		u.storeX(u.post(1, 1), u.x0);
		return 3;
	}
};

// x[r1++] = x[r0++]
struct Copy {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		const uint32_t * in = Run(e, 0, 0, 1, count);
		uint32_t * out = Run(e, 0, 1, 1, count);
		if (!in || !out) return false;
		for (uint32_t i = 0; i < count; i++) out[i] = in[i];  // in order: an overlapping copy repeats words
		Advance(e, 0, 1, count);
		Advance(e, 1, 1, count);
		instructions += 2ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.post(0, 1));
		u.storeX(u.post(1, 1), u.x0);
		return 2;
	}
};

// Adds the run at r0 in one memory into the run at r1 in the other.
template <int FROM, int INTO>
bool AddAcross(GpEngine & e, uint32_t count, uint64_t & instructions) {
	if (!Unscaled(e)) return false;
	const uint32_t * in = Run(e, FROM, 0, 1, count);
	uint32_t * out = Run(e, INTO, 1, 1, count);
	if (!in || !out) return false;
	uint32_t limited = 0;
	for (uint32_t i = 0; i < count; i++) out[i] = Word(SignedWord(out[i]) + SignedWord(in[i]), limited);
	Advance(e, 0, 1, count);
	Advance(e, 1, 1, count);
	SetLimit(e, limited);
	instructions += 4ULL * count;
	return true;
}

// y[r1++] += x[r0++]
struct AddXIntoY {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) { return AddAcross<0, 1>(e, count, instructions); }
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.post(0, 1));
		u.a = FromWord(u.y(u.r[1]));
		u.a = u.add(u.a, FromWord(u.x0));
		u.storeY(u.post(1, 1), u.limit(u.a));
		return 4;
	}
};

// x[r1++] += y[r0++]
struct AddYIntoX {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) { return AddAcross<1, 0>(e, count, instructions); }
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.y(u.post(0, 1));
		u.a = FromWord(u.x(u.r[1]));
		u.a = u.add(u.a, FromWord(u.x0));
		u.storeX(u.post(1, 1), u.limit(u.a));
		return 4;
	}
};

// y[r1++] = y[r0++] * x0
struct ScaleY : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.y0 = u.y(u.post(0, 1));
		u.a = u.mpy(u.y0, u.x0);
		u.storeY(u.post(1, 1), u.limit(u.a));
		return 3;
	}
};

// x[r2++] += x[r0++] * x[r5+9] + x[r1++] * x[r5+9]: two inputs mixed into a bus at one gain
struct MixTwoIntoBus {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!Unscaled(e)) return false;
		const uint32_t * in0 = Run(e, 0, 0, 1, count), * in1 = Run(e, 0, 1, 1, count);
		uint32_t * out = Run(e, 0, 2, 1, count);
		const uint32_t * gainAt = Run(e, 0, 5, 0, 1);
		if (!in0 || !in1 || !out || !gainAt) return false;
		uint32_t gainAddress = e.reg.r[REG_CODE_R0 + 5] + 9;
		if (e.reg.r[REG_CODE_M0 + 5] != 0xFFFFFF || gainAddress >= 0xC00) return false;
		const uint32_t * gainWord = e.x + gainAddress;
		if (Overlap(gainWord, 0, out, 1, count)) return false;
		bool saturating = e.reg.r[REG_CODE_SR] & SR_SM;
		uint32_t gain = *gainWord, limited = 0;
		for (uint32_t i = 0; i < count; i++) {
			int64_t bus = FromWord(out[i]);
			bus = Saturate(bus + Multiplied(gain, in0[i], saturating), saturating, limited);
			bus = Saturate(bus + Multiplied(gain, in1[i], saturating), saturating, limited);
			out[i] = Out(bus, limited);
		}
		Advance(e, 0, 1, count);
		Advance(e, 1, 1, count);
		Advance(e, 2, 1, count);
		SetLimit(e, limited);
		instructions += 10ULL * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.b = FromWord(u.x(u.r[2]));
		for (int input = 0; input < 2; input++) {
			u.x0 = u.x(u.post(input, 1));
			u.y0 = u.x(u.at(5, 9));
			u.a = u.mpy(u.y0, u.x0);
			u.b = u.add(u.b, u.a);
		}
		u.storeX(u.post(2, 1), u.limit(u.b));
		return 10;
	}
};

}  // namespace

const Kernel MIX_KERNELS[] = {
	{ RunLoop<AddInPlace>, 0x4C1A57946D82BE4DULL, 4, "add in place" },
	{ RunLoop<ScaleAddInPlace>, 0xA54E626480B4D1ABULL, 4, "scale-add in place" },
	{ RunLoop<ScaleInPlace>, 0xE0C8FA3E1A3A3B22ULL, 3, "scale in place" },
	{ RunLoop<AddBlocks>, 0xC415286D5953C4CAULL, 4, "add blocks" },
	{ RunLoop<CopyTwice>, 0x04EA519C2EA122C9ULL, 3, "copy twice" },
	{ RunLoop<Copy>, 0xA4FE2CE987B1769CULL, 2, "copy" },
	{ RunLoop<AddXIntoY>, 0x21500341DEB5CC1DULL, 4, "add X into Y" },
	{ RunLoop<AddYIntoX>, 0x8994EF567DA47865ULL, 4, "add Y into X" },
	{ RunLoop<ScaleY>, 0x2022DC4D3F057052ULL, 3, "scale Y" },
	{ RunLoop<MixTwoIntoBus>, 0x756DAAE98354A076ULL, 10, "mix two into bus" },
};
const uint32_t MIX_KERNEL_COUNT = sizeof MIX_KERNELS / sizeof MIX_KERNELS[0];

}  // namespace jet2audio
