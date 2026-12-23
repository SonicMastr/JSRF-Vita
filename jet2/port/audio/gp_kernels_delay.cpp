// Kernels for the delay effects: a feedback delay line, a modulated delay (two variants) and a delay with an
// envelope fed by half-scaled input. r5 points at the effect's state; its flag word at r5+4 bit 1 chooses whether the
// output is added to what the output buffer holds. Instruction counts follow the branches taken, as the processor
// counts them.
#include "gp_kernel_alu.h"
#include "gp_kernel_raw.h"
#include "gp_kernels.h"

namespace jet2audio {
namespace {

constexpr int32_t FLAGS_WORD = 4;
constexpr uint32_t ADD_TO_OUTPUT = 2;  // bit 1 of the flag word

// a = x[r0++] * y0, plus x[r4] when adding, into x[r4++]
struct DelayLineOutput {
	static bool Fast(GpEngine & e, uint32_t count, uint64_t & instructions) {
		if (!Unscaled(e) || e.reg.r[REG_CODE_M0 + 5] != 0xFFFFFF) return false;
		uint32_t flagAddress = e.reg.r[REG_CODE_R0 + 5] + FLAGS_WORD;
		const uint32_t * in = Run(e, 0, 0, 1, count);
		uint32_t * out = Run(e, 0, 4, 1, count);
		if (!in || !out || flagAddress >= 0xC00 || Overlap(e.x + flagAddress, 0, out, 1, count)) return false;
		bool adding = e.x[flagAddress] & ADD_TO_OUTPUT;
		bool saturating = e.reg.r[REG_CODE_SR] & SR_SM;
		uint32_t gain = e.reg.r[REG_CODE_Y0], limited = 0;
		for (uint32_t i = 0; i < count; i++) {
			int64_t a = Multiplied(gain, in[i], saturating);
			if (adding) {
				uint32_t held = out[i];
				// the carry of the last add stays when the last iteration does not add; it always does when this one does
				a = Saturate(Signed56(a + FromWord(held)), saturating, limited);
			}
			out[i] = Out(a, limited);
		}
		Advance(e, 0, 1, count);
		Advance(e, 4, 1, count);
		SetLimit(e, limited);
		instructions += (adding ? 7ULL : 5ULL) * count;
		return true;
	}
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.x0 = u.x(u.post(0, 1));
		u.a = u.mpy(u.y0, u.x0);
		u.x1 = u.x(u.at(5, FLAGS_WORD));
		uint32_t instructions = 5;
		if (u.x1 & ADD_TO_OUTPUT) {
			u.x0 = u.x(u.r[4]);
			u.a = u.addKeepingCarry(u.a, FromWord(u.x0));
			instructions += 2;
		}
		u.storeX(u.post(4, 1), u.limit(u.a));
		return instructions;
	}
};

// The delay time of the modulated delay is moved towards the target r5+13 by at most a step and kept between
// r5+2 and r5+3; then the delayed sample is read from Y, and the input written into the line at r5+12.
// STORE_FILTERED: whether the line takes the filtered sample (a) or the input word (x0).
template <bool STORE_FILTERED>
struct ModulatedDelay : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.a = FromWord(u.x(u.post(0, 1)));
		u.x0 = u.limit(u.a);
		u.y0 = u.x(u.at(5, 11));
		u.a = u.mpy(u.y0, u.x0);
		u.a = u.sub(u.a, FromWord(u.y0));
		u.x0 = u.x(u.at(5, 12));
		u.a = u.add(u.a, FromWord(u.x0));
		u.x0 = u.x(u.at(5, 13));
		u.y0 = u.x(u.at(5, 2));
		u.x1 = u.x(u.at(5, 3));
		uint32_t instructions = 11 + 1;  // up to the first branch, and it
		if (u.cmp(u.a, FromWord(u.x0)).lessOrEqual()) {
			if (u.cmp(u.a, FromWord(u.y0)).greaterOrEqual()) {
				instructions += 2;
			} else {
				u.a = u.add(u.a, FromWord(u.x1));
				instructions += 3;
			}
		} else {
			u.a = u.sub(u.a, FromWord(u.x1));
			instructions += 2;
		}
		u.r[1] = u.limit(u.a);
		u.x0 = u.y(u.r[1]);
		u.y0 = u.x(u.at(5, 10));
		u.a = u.mpy(u.y0, u.x0);
		u.x0 = u.x(u.post(2, 1));
		u.a = u.add(u.a, FromWord(u.x0));
		u.r[4] = u.x(u.at(5, 12));
		if constexpr (STORE_FILTERED) u.storeY(u.post(4, 1), u.limit(u.a));
		else u.storeY(u.post(4, 1), u.x0);
		u.storeX(u.at(5, 12), u.r[4]);
		u.x0 = u.x(u.r[3]);
		u.x1 = u.x(u.at(5, FLAGS_WORD));
		instructions += 12;
		if (u.x1 & ADD_TO_OUTPUT) {
			u.a = u.add(u.a, FromWord(u.x0));
			instructions += 1;
		}
		u.storeX(u.post(3, 1), u.limit(u.a));
		// wrap the line's write position back to its start
		u.x0 = u.x(u.at(5, 12));
		u.a = FromWord(u.x(u.at(5, 13)));
		instructions += 5;
		if (!u.cmp(u.a, FromWord(u.x0)).greaterOrEqual()) {
			u.x0 = u.x(u.at(5, 2));
			u.storeX(u.at(5, 12), u.x0);
			instructions += 2;
		}
		return instructions + 1;  // nop
	}
};

// a = x[r2++] / 2 + 0.5, x[r0++] * a, plus x[r1] when adding, into x[r1++]
struct EnvelopedDelay : NoFast {
	template <bool E>
	static uint32_t Step(KernelAlu<E> & u) {
		u.a = FromWord(u.x(u.post(2, 1)));
		u.a = u.asr(u.a, 1);
		u.a = u.add(u.a, FromWord(0x400000));
		u.x0 = u.limit(u.a);
		u.y0 = u.x(u.post(0, 1));
		u.a = u.mpy(u.y0, u.x0);
		u.x1 = u.x(u.at(5, FLAGS_WORD));
		uint32_t instructions = 9;
		if (u.x1 & ADD_TO_OUTPUT) {
			u.x0 = u.x(u.r[1]);
			u.a = u.add(u.a, FromWord(u.x0));
			instructions += 2;
		}
		u.storeX(u.post(1, 1), u.limit(u.a));
		return instructions;
	}
};

}  // namespace

const Kernel DELAY_KERNELS[] = {
	{ RunLoop<DelayLineOutput>, 0xFA1ECC78D8E7D601ULL, 8, "delay line output" },
	{ RunLoop<ModulatedDelay<true>>, 0xCC4A7E92937AB8E7ULL, 45, "modulated delay" },
	{ RunLoop<ModulatedDelay<false>>, 0xB8DC74BF2049F605ULL, 45, "modulated delay, input fed back" },
	{ RunLoop<EnvelopedDelay>, 0xAA6BCE387A44814BULL, 13, "enveloped delay" },
};
const uint32_t DELAY_KERNEL_COUNT = sizeof DELAY_KERNELS / sizeof DELAY_KERNELS[0];

}  // namespace jet2audio
