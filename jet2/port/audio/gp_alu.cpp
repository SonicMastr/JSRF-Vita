// The data ALU (gp_alu.h). Bytes 0x80-0xFF multiply (1QQQdkkk); bytes 0x00-0x7F add, subtract, compare and work on
// the bits of A1 (0JJJdkkk). One function is compiled for each byte, so that the choice between them is made once,
// when the instruction is translated.
#include <utility>

#include "gp_alu.h"
#include "gp_engine.h"
#include "gp_flags.h"

namespace jet2audio {
namespace {

// The two registers of QQQ: x0x0, y0y0, x1x0, y1y0, x0y1, y0x0, x1y0, y1x1.
constexpr int MULTIPLIERS[8][2] = { { REG_CODE_X0, REG_CODE_X0 }, { REG_CODE_Y0, REG_CODE_Y0 }, { REG_CODE_X1, REG_CODE_X0 },
	{ REG_CODE_Y1, REG_CODE_Y0 }, { REG_CODE_X0, REG_CODE_Y1 }, { REG_CODE_Y0, REG_CODE_X0 }, { REG_CODE_X1, REG_CODE_Y0 },
	{ REG_CODE_Y1, REG_CODE_X1 } };

// The operand that JJJ 2 to 7 name: X or Y, a register pair of 48 bits, or one word.
template <int JJJ>
int64_t Operand(const GpEngine & e) {
	const uint32_t * r = e.reg.r;
	if constexpr (JJJ < 4) {
		constexpr int LOW = JJJ == 2 ? REG_CODE_X0 : REG_CODE_Y0;
		return FromWord(r[LOW + 1]) | r[LOW];
	} else {
		constexpr int WORD[4] = { REG_CODE_X0, REG_CODE_Y0, REG_CODE_X1, REG_CODE_Y1 };
		return FromWord(r[WORD[JJJ - 4]]);
	}
}

inline int64_t Magnitude(int64_t v) { return v < 0 ? -v : v; }

template <int B>
void Multiply(GpEngine & e) {
	constexpr int QQQ = B >> 4 & 7;
	constexpr bool NEGATE = B & 4, ACCUMULATE = B & 2, ROUND = B & 1;
	int64_t & a = e.reg.acc[B >> 3 & 1];
	const int64_t product = Product(e.reg.r[MULTIPLIERS[QQQ][0]], e.reg.r[MULTIPLIERS[QQQ][1]]) * (NEGATE ? -1 : 1);
	a = ACCUMULATE ? Accumulated(e, a, product) : ProductResult(e, product);
	if (ROUND) a = RoundedResult(e, a);
}

// JJJ = 0: with the other accumulator, or with half of this one.
template <int K>
void Group0(GpEngine & e, int64_t & a, int64_t other) {
	if constexpr (K == 1) a = other;                                      // tfr
	if constexpr (K == 2) a = Add(e, a >> 1, other);                      // addr
	if constexpr (K == 3) SetFlags(e, a);                                 // tst
	if constexpr (K == 5) Subtract(e, a, other);                          // cmp
	if constexpr (K == 6) a = Subtract(e, a >> 1, other);                 // subr
	if constexpr (K == 7) Subtract(e, Magnitude(a), Magnitude(other));    // cmpm
}

// B becomes A when A is not less, by the numbers (max) or by their magnitudes (maxm). C says that it did.
void Maximum(GpEngine & e, bool byMagnitude) {
	int64_t a = e.reg.acc[0], b = e.reg.acc[1];
	if (byMagnitude) a = Magnitude(a), b = Magnitude(b);
	SetCarry(e, a >= b);
	if (a >= b) e.reg.acc[1] = e.reg.acc[0];
}

// JJJ = 1: with the other accumulator, or with twice this one.
template <int D, int K>
void Group1(GpEngine & e, int64_t & a, int64_t other) {
	if constexpr (K == 0) a = Add(e, a, other);                           // add
	if constexpr (K == 1) SetFlags(e, a = e.Round(a));                    // rnd
	if constexpr (K == 2) a = Add(e, a * 2, other);                       // addl
	if constexpr (K == 3) SetFlags(e, a = 0);                             // clr
	if constexpr (K == 4) a = Subtract(e, a, other);                      // sub
	if constexpr (K == 5) Maximum(e, D == 0);                             // max, maxm
	if constexpr (K == 6) a = Subtract(e, a * 2, other);                  // subl
	if constexpr (K == 7) SetMiddleWord(e, a, ~MiddleWord(a) & WORD_MASK);  // not
}

// A1 one place to the left or the right. The bit that leaves it goes to C, and `in` takes the free place.
void ShiftMiddleWord(GpEngine & e, int64_t & a, bool left, uint32_t in) {
	const uint32_t word = MiddleWord(a);
	const uint32_t out = left ? word >> 23 : word & 1;
	SetMiddleWord(e, a, left ? (word << 1 & WORD_MASK) | in : word >> 1 | in << 23);
	SetCarry(e, out);
}

// JJJ = 2 and 3: with X and with Y, and what has one operand, to the right and to the left.
template <int JJJ, int K>
void Group2And3(GpEngine & e, int64_t & a) {
	constexpr bool LEFT = JJJ == 3;
	const uint32_t carry = Status(e) & SR_C;
	if constexpr (K == 0) a = Add(e, a, Operand<JJJ>(e));                 // add
	if constexpr (K == 1) a = Add(e, a, Operand<JJJ>(e), carry);          // adc
	if constexpr (K == 2) a = Shifted(e, a, 1, LEFT);                     // asr, asl
	if constexpr (K == 3) ShiftMiddleWord(e, a, LEFT, 0);                 // lsr, lsl
	if constexpr (K == 4) a = Subtract(e, a, Operand<JJJ>(e));            // sub
	if constexpr (K == 5) a = Subtract(e, a, Operand<JJJ>(e), carry);     // sbc
	if constexpr (K == 6) a = LEFT ? Subtract(e, 0, a) : Absolute(e, a);  // abs, neg
	if constexpr (K == 7) ShiftMiddleWord(e, a, LEFT, carry);             // ror, rol
}

// JJJ = 4 to 7: with one word.
template <int JJJ, int K>
void Group4To7(GpEngine & e, int64_t & a) {
	const int64_t operand = Operand<JJJ>(e);
	const uint32_t word = MiddleWord(operand);
	if constexpr (K == 0) a = Add(e, a, operand);                         // add
	if constexpr (K == 1) a = operand;                                    // tfr
	if constexpr (K == 2) SetMiddleWord(e, a, MiddleWord(a) | word);      // or
	if constexpr (K == 3) SetMiddleWord(e, a, MiddleWord(a) ^ word);      // eor
	if constexpr (K == 4) a = Subtract(e, a, operand);                    // sub
	if constexpr (K == 5) Subtract(e, a, operand);                        // cmp
	if constexpr (K == 6) SetMiddleWord(e, a, MiddleWord(a) & word);      // and
	if constexpr (K == 7) Subtract(e, Magnitude(a), Magnitude(operand));  // cmpm
}

template <int B>
void Operation(GpEngine & e) {
	if constexpr (B >= 0x80) {
		Multiply<B>(e);
	} else {
		constexpr int JJJ = B >> 4 & 7, D = B >> 3 & 1, K = B & 7;
		int64_t & a = e.reg.acc[D];
		if constexpr (JJJ == 0) Group0<K>(e, a, e.reg.acc[1 - D]);
		else if constexpr (JJJ == 1) Group1<D, K>(e, a, e.reg.acc[1 - D]);
		else if constexpr (JJJ < 4) Group2And3<JJJ, K>(e, a);
		else Group4To7<JJJ, K>(e, a);
	}
}

// 0x00 is "move" (nothing to do); 0x08 and the two forms with K = 4 in group 0 are not instructions.
constexpr bool Defined(int b) {
	if (b >= 0x80 || (b >> 4 & 7) != 0) return true;
	return (b & 7) == 0 ? (b >> 3 & 1) == 0 : (b & 7) != 4;
}

template <int B>
constexpr AluFunction Entry() {
	if constexpr (Defined(B)) return &Operation<B>;
	else return nullptr;
}

template <int... B>
constexpr AluFunction Lookup(int b, std::integer_sequence<int, B...>) {
	constexpr AluFunction table[] = { Entry<B>()... };
	return table[b];
}

}  // namespace

AluFunction AluFor(uint8_t byte) {
	return Lookup(byte, std::make_integer_sequence<int, 256>{});
}

}  // namespace jet2audio
