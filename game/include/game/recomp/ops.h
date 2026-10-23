#pragma once
// Operations the translated code calls instead of writing them out at every site (spec M13-D4..D7): the ones with
// several outcomes (division, x87 rounding and comparison), the string instructions, and the x87 transcendentals,
// which go through hooks so the hybrid host can run the exact x87 instruction (M10-D2).
#include <cmath>
#include <cstdint>

#include "game/recomp/cpu.h"

namespace game::recomp {

inline double x87_arithmetic_result(double result, double first, double second) {
    // Intel SDM vol. 1, 4.8.3.7: a masked invalid operation on numeric operands
    // returns negative FP indefinite. VFP instead creates positive default NaN.
    // Do not canonicalize an existing operand NaN (M15 floating-point note).
    if (std::isnan(result) && !std::isnan(first) && !std::isnan(second))
        return as_f64(0xFFF8000000000000ull);
    return result;
}
inline double host_x87_result(double result, double first, double second) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__SSE__)
    // Preserve the PC's existing arithmetic and hot path.
    (void)first;
    (void)second;
    return result;
#else
    return x87_arithmetic_result(result, first, second);
#endif
}
inline double x87_add(double a, double b) { return host_x87_result(a + b, a, b); }
inline double x87_subtract(double a, double b) { return host_x87_result(a - b, a, b); }
inline double x87_multiply(double a, double b) { return host_x87_result(a * b, a, b); }
inline double x87_divide(double a, double b) { return host_x87_result(a / b, a, b); }
inline double x87_sqrt(double a) { return host_x87_result(std::sqrt(a), a, a); }

// --- Division (DIV, IDIV) ----------------------------------------------------------------------------------------
// x86 raises #DE on a zero divisor or a quotient that does not fit; the game's code never does, so either stops.
//
// The game's divisions almost all begin with XOR EDX,EDX (DIV) or CDQ (IDIV), so the dividend fits in 32 bits (236 of the
// translation's 240 DIV and IDIV sites have one in the eight instructions before them). For those
// a 32-bit division leaves the same quotient and remainder, and on ARMv7 it is far cheaper: the Cortex-A9 has no divide
// instruction, and GCC calls __aeabi_uidivmod for 32 bits but the much longer __aeabi_uldivmod (__udivmoddi4) for 64
// (the Razor capture of the Dogenzaka stage, M18: __udivmoddi4 and __udivsi3 were 1.3% of the game's samples).

inline void div32(uint32_t& eax, uint32_t& edx, uint32_t divisor, uint32_t at) {
    if (divisor == 0) stop(at, "DIV by zero");
    if (edx == 0) {   // a 32-bit dividend: its quotient always fits
        const uint32_t dividend = eax;
        eax = dividend / divisor;
        edx = dividend % divisor;
        return;
    }
    const uint64_t dividend = (uint64_t(edx) << 32) | eax;
    const uint64_t q = dividend / divisor;
    if (q > 0xFFFFFFFFu) stop(at, "DIV quotient overflow");
    eax = uint32_t(q);
    edx = uint32_t(dividend % divisor);
}

inline void idiv32(uint32_t& eax, uint32_t& edx, uint32_t divisor, uint32_t at) {
    const int32_t d = int32_t(divisor);
    if (d == 0) stop(at, "IDIV by zero");
    if (edx == ((eax & 0x80000000u) ? 0xFFFFFFFFu : 0u)) {   // CDQ's sign extension: a 32-bit dividend
        const int32_t dividend = int32_t(eax);
        // INT32_MIN / -1 is 2^31, which x86's quotient cannot hold (the 64-bit path's overflow below).
        if (dividend == INT32_MIN && d == -1) stop(at, "IDIV quotient overflow");
        // C++ truncates toward zero and gives the remainder the dividend's sign, as IDIV does.
        eax = uint32_t(dividend / d);
        edx = uint32_t(dividend % d);
        return;
    }
    const int64_t dividend = int64_t((uint64_t(edx) << 32) | eax);
    if (dividend == INT64_MIN && d == -1) stop(at, "IDIV quotient overflow");
    const int64_t q = dividend / d;
    if (q > INT32_MAX || q < INT32_MIN) stop(at, "IDIV quotient overflow");
    eax = uint32_t(int32_t(q));
    edx = uint32_t(int32_t(dividend % d));
}

inline void div16(uint32_t& eax, uint32_t& edx, uint16_t divisor, uint32_t at) {
    const uint32_t dividend = ((edx & 0xFFFF) << 16) | (eax & 0xFFFF);
    if (divisor == 0) stop(at, "DIV by zero");
    const uint32_t q = dividend / divisor;
    if (q > 0xFFFF) stop(at, "DIV quotient overflow");
    eax = (eax & 0xFFFF0000u) | q;
    edx = (edx & 0xFFFF0000u) | (dividend % divisor);
}

inline void div8(uint32_t& eax, uint8_t divisor, uint32_t at) {
    const uint32_t dividend = eax & 0xFFFF;
    if (divisor == 0) stop(at, "DIV by zero");
    const uint32_t q = dividend / divisor;
    if (q > 0xFF) stop(at, "DIV quotient overflow");
    eax = (eax & 0xFFFF0000u) | ((dividend % divisor) << 8) | q;
}

// --- x87 (M13-D5) ------------------------------------------------------------------------------------------------
// An x87 register holds a 64-bit significand, and the precision control (53 bits in this game) rounds only the results
// of FADD, FSUB, FMUL, FDIV and FSQRT. The translation keeps every value as a double, so a value that reaches a
// register any other way is rounded to 53 bits at once, where the x87 rounds it only at the next arithmetic
// instruction: the transcendentals' results (FSIN ... FYL2X), the constants (FLDPI, FLDL2E ...), FILD of a 64-bit
// integer above 2^53, FLD of an 80-bit value, and a value crossing the hybrid host's boundary (FSTP qword). The next
// operation can then differ in its last bit. This is a documented deviation of the translation (spec M13-D5); the
// sequences where the game depends on it (0x0014C7D0's FPATAN; FMUL; FISTP) are hand-written overrides (spec M10).

// The rounding the control word's RC field (bits 10-11) selects: 0 nearest (ties to even), 1 down, 2 up, 3 toward 0.
// This is the definition (std:: library calls, which are software routines on the Cortex-A9: VFPv3 has no
// round-to-integral instruction); x87_round below gives the same result faster, and the unit tests hold it to this one.
inline double x87_round_reference(double v, uint16_t control) {
    switch ((control >> 10) & 3) {
        case 0: {
            // To nearest, ties to even, whatever the host's own rounding mode is (std::nearbyint follows that).
            const double down = std::floor(v);
            const double above = v - down;
            if (above < 0.5) return down;
            if (above > 0.5) return down + 1.0;
            return std::fmod(down, 2.0) == 0.0 ? down : down + 1.0;
        }
        case 1: return std::floor(v);
        case 2: return std::ceil(v);
        default: return std::trunc(v);
    }
}

// Every double of magnitude 2^52 or more is an integer, and for a smaller one adding 2^52 (subtracting, for a negative
// one) leaves no fraction bits: the addition itself rounds to the nearest integer, ties to even, and taking 2^52 back is
// exact. That needs round-to-nearest in the host (M15-D13 clears the Vita's FPSCR RMode for every guest thread; the PC
// never changes it) and each operation rounded to double (the build forbids FMA contraction and fast-math, and
// /fp:strict keeps MSVC x86 off the x87's 64-bit registers); a compiler that keeps excess precision uses the reference.
// The same trick as game/convert.h's round_half_even, with the reference's results at zero: a zero keeps its sign
// (floor(-0.0) is -0.0) and every nonzero magnitude below 1/2 gives +0.0 (the reference's down + 1.0 or floor(v) with v
// positive; -1 + 1.0 is +0.0 in round-to-nearest).
constexpr double kX87TwoTo52 = 4503599627370496.0;
constexpr double kX87TwoTo31 = 2147483648.0;

// The x87's rounding to an integral double (FRNDINT, and the first step of FIST/FISTP and _ftol). The game runs with
// the control word 0x027F, round to nearest, so that is the fast path (no floor or fmod library call); toward zero is
// the other cheap mode (a hardware int32 conversion for a magnitude below 2^31). Down and up, and every NaN, infinity
// and magnitude the fast paths exclude, use the reference.
inline double x87_round(double v, uint16_t control) {
    const unsigned mode = (control >> 10) & 3;
    if (mode == 0) {
        if (v == 0.0) return v;   // +0 or -0: the reference returns floor(v), the zero itself
#if !defined(__FLT_EVAL_METHOD__) || __FLT_EVAL_METHOD__ == 0
        if (std::fabs(v) < kX87TwoTo52) return v >= 0.0 ? (v + kX87TwoTo52) - kX87TwoTo52 : (v - kX87TwoTo52) + kX87TwoTo52;
#endif
    } else if (mode == 3) {
        // Hardware int32 conversion truncates toward zero; its zero has no sign, so the sign comes from v.
        if (std::fabs(v) < kX87TwoTo31) {
            const int32_t whole = int32_t(v);
            return whole != 0 ? double(whole) : (std::signbit(v) ? -0.0 : 0.0);
        }
    }
    return x87_round_reference(v, control);
}

// An int64 as a double. A value in int32 range converts with one hardware instruction; the general conversion is a
// library routine on the Cortex-A9 (__aeabi_l2d, 0.25 ms of the heavy window's game thread in _ftol's FILD).
inline double x87_int64_to_double(int64_t value) {
    if (value >= INT32_MIN && value <= INT32_MAX) return double(int32_t(value));
    return double(value);
}

// FIST/FISTP to `Bits` bits: the rounded value, or the integer indefinite (only the sign bit) when it is NaN or out
// of range, as the x87 stores with the invalid exception masked.
template <int Bits>
inline int64_t x87_to_int(double v, uint16_t control) {
    const double r = x87_round(v, control);
    // An integral double below 2^31 in magnitude (NaN fails the test) converts with the hardware instruction, exactly;
    // narrower stores (16 bits) have a smaller range to check first.
    if constexpr (Bits >= 32) {
        if (std::fabs(r) < kX87TwoTo31) return int64_t(int32_t(r));
    }
    const double limit = std::ldexp(1.0, Bits - 1);
    if (!(r >= -limit && r < limit)) return int64_t(uint64_t(1) << (Bits - 1));   // its low Bits bits: 0x80..0
    return int64_t(r);
}
template <>
inline int64_t x87_to_int<64>(double v, uint16_t control) {
    const double r = x87_round(v, control);
    if (std::fabs(r) < kX87TwoTo31) return int64_t(int32_t(r));
    if (!(r >= -9223372036854775808.0 && r < 9223372036854775808.0)) return INT64_MIN;
    return int64_t(r);
}

// FCOM/FUCOM/FTST: the condition bits in the status word for ST0 against `b`: C3 C2 C0 = 000 greater, 001 less,
// 100 equal, 111 unordered (C0 is bit 8, C2 bit 10, C3 bit 14).
inline uint16_t x87_compare(double a, double b) {
    if (a > b) return 0;
    if (a < b) return 0x0100;
    if (a == b) return 0x4000;
    return 0x4500;
}

// The status word's sticky exception flags (bits 0-5), which FNSTSW reports and which reach EAX through FNSTSW AX
// (0x00157BF0 and 0x00116440 return them). With every exception masked (control word 0x027F) none changes a result;
// only FNCLEX, FNINIT and FLDENV clear them, and the game's code runs none (two FNCLEX are in CRT code, 0x0017BF83 and
// 0x0017F031). The translation keeps them in Cpu::x87_status:
// - PE (precision, 0x20): every inexact result sets it, so after the first at boot it is always set; FNSTSW reports
//   it set and nothing tracks it.
// - DE (denormal operand, 0x02): an x87 instruction whose memory operand is a denormal float or double sets it
//   (x87_f32, x87_f64).
// - UE (underflow, 0x10): a store that underflows (x87_fst_f32, x87_fst_f64): its value, rounded with an unbounded
//   exponent, is below the destination's smallest normal, and the stored value is inexact. A double store sets it for
//   every denormal double, a documented approximation (spec M13-D5; see x87_fst_f64).
// - IE, ZE and OE (invalid, division by zero, overflow) are not tracked.
// The hybrid host keeps the FPU's own flags and these the same in both directions at every crossing (M13-D11).
constexpr uint16_t kX87Precision = 0x0020;
constexpr uint16_t kX87Underflow = 0x0010;
constexpr uint16_t kX87Denormal = 0x0002;
constexpr uint16_t kX87StickyMask = 0x003F;

// MXCSR's precision flag (PE, bit 5). The translation does not collect the sticky flags of its own SSE work (spec
// M13-D6); of those, PE is the one the original always has: every inexact SSE result sets it, and nothing clears it,
// since the game runs no LDMXCSR. So STMXCSR, the game's one reader of MXCSR (0x0015F0F1, into the hashed global
// 0x00265150), reports it set, as FNSTSW reports the x87's PE. The other flags stay as Cpu::mxcsr holds them. Until
// M14 the hybrid host's own SSE code set PE in the one MXCSR both shared, which hid the gap; the guest-entry switch
// now keeps the guest's MXCSR across host functions (spec M14-D10).
constexpr uint32_t kMxcsrPrecision = 0x0020;

// FNSTSW: the condition bits with the stack's TOP field (bits 11-13), which a stack of `depth` values puts at
// (8 - depth) mod 8, and the sticky flags.
inline uint16_t x87_status_word(uint16_t conditions, uint32_t depth, uint16_t sticky) {
    return uint16_t((conditions & 0x4700) | (((8 - depth) & 7) << 11) | (sticky & kX87StickyMask) | kX87Precision);
}

// The x87's memory operands in single and double format: FLD (and every arithmetic instruction with an m32 or m64
// operand) reads one through x87_f32 or x87_f64; FST and FSTP m32 or m64 convert the value they write with
// x87_fst_f32 or x87_fst_f64. The game's translation has 14,354 single and 1,097 double loads, and 5,226 single and
// 452 double stores (spec M18 T5.2). Each helper is in two parts:
// - the part every site runs, forced inline: integer compares of the operand's magnitude (its bits without the sign),
//   which find the rare operands with an effect (a denormal, a NaN, a value too small for the format), then the
//   conversion;
// - the rest, outlined (and marked cold for GCC and Clang): the whole rule, run for those rare operands only.
// Each part is written `if (common) return the conversion; return the rule;`, with the common test marked likely
// (JSRF_RC_X87_COMMON) and kept to one compare where it can be: GCC at -Os lays the `if` arm on the straight path,
// whatever the hint, and the other order put the conversion at the function's end, two taken branches away from
// every site, with the call to the rule on the straight path instead.
// When they were only `inline`, GCC at -Os called them out of line from every site, with the caller's x87 and SSE
// values spilled around each call: on the Vita x87_store_f32 and x87_f32 took 1.66 and 1.14 ms of the game thread's
// tick in the heavy window (the M18 T6 profile, device run d). The tests are integer compares on the bits, not VFP
// compares, and send the rule every operand it could change (tests/game/test_recomp_fixtures.cpp checks the split
// against the rule as one function on every exponent edge).
#if defined(__GNUC__)
#define JSRF_RC_X87_INLINE __attribute__((always_inline)) inline
#define JSRF_RC_X87_OUTLINED __attribute__((cold, noinline)) inline
#define JSRF_RC_X87_COMMON(condition) __builtin_expect(!!(condition), 1)
#elif defined(_MSC_VER)
#define JSRF_RC_X87_INLINE __forceinline
#define JSRF_RC_X87_OUTLINED __declspec(noinline) inline
#define JSRF_RC_X87_COMMON(condition) (condition)
#else
#define JSRF_RC_X87_INLINE inline
#define JSRF_RC_X87_OUTLINED inline
#define JSRF_RC_X87_COMMON(condition) (condition)
#endif

// An x87 memory operand in single or double format, read as the x87 does: a denormal one sets DE, and a signalling
// NaN becomes its quiet NaN with the same payload (the x87 also sets IE, which FNSTSW does not track: spec M13-D6).
// The quiet bit is set here, not left to the conversion: Clang folds a float widened to double and narrowed again
// into nothing, which kept the signalling bit through FLD m32 / FSTP m32, and an m64 operand has no conversion at all.
// A NaN's magnitude bits are above the infinity's, so one compare finds it; an infinity and a quiet NaN are unchanged.
JSRF_RC_X87_OUTLINED double x87_f32_rule(Cpu& c, uint32_t bits) {
    if ((bits & 0x7F800000u) == 0 && (bits & 0x007FFFFFu) != 0) c.x87_status |= kX87Denormal;
    if ((bits & 0x7FFFFFFFu) > 0x7F800000u) bits |= 0x00400000u;
    return double(as_f32(bits));
}
JSRF_RC_X87_OUTLINED double x87_f64_rule(Cpu& c, uint64_t bits) {
    if ((bits & 0x7FF0000000000000ull) == 0 && (bits & 0x000FFFFFFFFFFFFFull) != 0) c.x87_status |= kX87Denormal;
    if ((bits & 0x7FFFFFFFFFFFFFFFull) > 0x7FF0000000000000ull) bits |= 0x0008000000000000ull;
    return as_f64(bits);
}
// Only a NaN (a magnitude above the infinity's) or a denormal (a magnitude from 1 to the largest fraction, all below
// the smallest normal) has an effect; zero, the normal numbers and the infinities convert as they are. The denormal
// compare takes 1 off first, so zero's magnitude wraps to the top and is not one.
JSRF_RC_X87_INLINE double x87_f32(Cpu& c, uint32_t bits) {
    const uint32_t magnitude = bits & 0x7FFFFFFFu;
    if (JSRF_RC_X87_COMMON(magnitude <= 0x7F800000u && magnitude - 1u >= 0x007FFFFFu)) return double(as_f32(bits));
    return x87_f32_rule(c, bits);
}
JSRF_RC_X87_INLINE double x87_f64(Cpu& c, uint64_t bits) {
    const uint64_t magnitude = bits & 0x7FFFFFFFFFFFFFFFull;
    if (JSRF_RC_X87_COMMON(magnitude <= 0x7FF0000000000000ull && magnitude - 1u >= 0x000FFFFFFFFFFFFFull))
        return as_f64(bits);
    return x87_f64_rule(c, bits);
}

// FST/FSTP to single or double format: the value converted, and UE when the store underflows. The translation writes
// the result through its own Memory: `mem.store_f32(address, x87_fst_f32(c, v))`, so a native build's store is
// DirectMemory's, from the base in a register (spec M16-D9).
// The x87 detects tininess after rounding: the value rounded to the destination's precision with an unbounded
// exponent is not zero and below the smallest normal (Intel SDM vol. 1, 4.9.1.5); with underflow masked it reports UE
// only when the stored, denormalized value is also inexact. To 24 bits and to nearest (FST's only rounding in the
// translation, spec M13-D5), a magnitude rounds below FLT_MIN (2^-126) exactly when it is below 2^-126 - 2^-151
// (0x380FFFFFF0000000): the midpoint between 2^-126 and the largest 24-bit value under it, 2^-126 - 2^-150, which ties
// to 2^-126 (the even one). From there up to FLT_MIN a value is not tiny, though stored as a denormal it may round, so
// it sets no UE (tests/game_hybrid/test_x87_store_hardware.cpp checks this rule against the PC's x87).
JSRF_RC_X87_OUTLINED float x87_fst_f32_rule(Cpu& c, double v) {
    const float f = float(v);
    const uint64_t magnitude = bits_of(v) & 0x7FFFFFFFFFFFFFFFull;
    if (magnitude != 0 && magnitude < 0x380FFFFFF0000000ull && double(f) != v) c.x87_status |= kX87Underflow;
    return f;
}
// Only a value that is not zero and below FLT_MIN can underflow: a magnitude from 1 to just below FLT_MIN's double,
// 2^-126 = 0x3810000000000000 (exponent field 1023 - 126 = 897), goes to the rule, which decides the rest. The compare
// takes 1 off first, so zero's magnitude wraps to the top; an infinity or a NaN is above.
JSRF_RC_X87_INLINE float x87_fst_f32(Cpu& c, double v) {
    const uint64_t magnitude = bits_of(v) & 0x7FFFFFFFFFFFFFFFull;
    if (JSRF_RC_X87_COMMON(magnitude - 1u >= 0x380FFFFFFFFFFFFFull)) return float(v);
    return x87_fst_f32_rule(c, v);
}
// The value is already a double, and UE is set for every one in the denormal range (a magnitude from 1 to the largest
// fraction). That is the rule's approximation, a documented deviation (spec M13-D5): the x87's register has a 15-bit
// exponent, so it holds such a value exactly, and its FSTP m64 sets UE only when the store must round. A rounded
// arithmetic result does set it; a denormal double loaded and stored back, or an exact result, sets none. A double
// cannot show whether the x87's value was exact.
JSRF_RC_X87_INLINE double x87_fst_f64(Cpu& c, double v) {
    const uint64_t magnitude = bits_of(v) & 0x7FFFFFFFFFFFFFFFull;
    if (JSRF_RC_X87_COMMON(magnitude - 1u >= 0x000FFFFFFFFFFFFFull)) return v;
    c.x87_status |= kX87Underflow;
    return v;
}
// FST/FSTP through the tracked accessors (store_f32, store_f64, which check the write hook and read the global base):
// for the native hot paths written outside the translation (host_native/runtime: the collision gather, the
// attachment simulation) and the tests. The translation never calls these.
JSRF_RC_X87_INLINE void x87_store_f32(Cpu& c, uint32_t address, double v) {
    store_f32(address, x87_fst_f32(c, v));
}
JSRF_RC_X87_INLINE void x87_store_f64(Cpu& c, uint32_t address, double v) {
    store_f64(address, x87_fst_f64(c, v));
}
#undef JSRF_RC_X87_INLINE
#undef JSRF_RC_X87_OUTLINED
#undef JSRF_RC_X87_COMMON

// The x87's transcendental and remainder instructions. A null hook runs the portable body (std::); the hybrid host
// installs bodies that run the instruction itself (game/hybrid/src/recomp_rows.cpp), whose results are then rounded to
// a double (see the x87 note above).
struct X87Ops {
    double (*fsin)(double) = nullptr;
    double (*fcos)(double) = nullptr;
    double (*fptan)(double) = nullptr;           // the tangent; FPTAN also pushes 1.0
    double (*fpatan)(double y, double x) = nullptr;
    double (*f2xm1)(double) = nullptr;
    double (*fyl2x)(double x, double y) = nullptr;
    double (*fyl2xp1)(double x, double y) = nullptr;
    double (*fscale)(double v, double scale) = nullptr;
    double (*fprem)(double a, double b) = nullptr;
};
inline const X87Ops* g_x87_ops = nullptr;

inline double x87_fsin(double v) {
    return g_x87_ops && g_x87_ops->fsin ? g_x87_ops->fsin(v) : std::sin(v);
}
inline double x87_fcos(double v) {
    return g_x87_ops && g_x87_ops->fcos ? g_x87_ops->fcos(v) : std::cos(v);
}
inline double x87_fptan(double v) {
    return g_x87_ops && g_x87_ops->fptan ? g_x87_ops->fptan(v) : std::tan(v);
}
inline double x87_fpatan(double y, double x) {
    return g_x87_ops && g_x87_ops->fpatan ? g_x87_ops->fpatan(y, x) : std::atan2(y, x);
}
inline double x87_f2xm1(double v) {
    return g_x87_ops && g_x87_ops->f2xm1 ? g_x87_ops->f2xm1(v) : std::exp2(v) - 1.0;
}
// FYL2X: ST1 * log2(ST0), with ST0 = x and ST1 = y.
inline double x87_fyl2x(double x, double y) {
    return g_x87_ops && g_x87_ops->fyl2x ? g_x87_ops->fyl2x(x, y) : y * std::log2(x);
}
inline double x87_fyl2xp1(double x, double y) {
    return g_x87_ops && g_x87_ops->fyl2xp1 ? g_x87_ops->fyl2xp1(x, y) : y * (std::log1p(x) / std::log(2.0));
}
// FSCALE: ST0 * 2^trunc(ST1).
inline double x87_fscale(double v, double scale) {
    return g_x87_ops && g_x87_ops->fscale ? g_x87_ops->fscale(v, scale) : std::ldexp(v, int(std::trunc(scale)));
}
// C's fmod without a library call (spec M22-R3: newlib's is an integer-and-soft-float routine on the Cortex-A9, 0.5 ms of the
// heavy window's game thread, plus __aeabi_dadd). Long division in binary on the doubles: with r = |a| and t = |b| * 2^k the
// largest multiple of |b| by a power of two that does not exceed r, t <= r < 2t, so r - t is exact (Sterbenz's lemma), and
// the loop repeats for k, k-1, ... 0. The result is exactly fmod's, which is exact for every input. Only finite a and
// normal a, b are handled here, and only an exponent gap up to 64 (the game's angles are within a few octaves of 2 pi);
// everything else (zero, denormal, infinity, NaN, a huge gap) is std::fmod's. The remainder takes a's sign, a zero
// remainder too (fmod(-4, 2) is -0.0), as C requires and the x87's FPREM leaves.
inline double exact_fmod(double a, double b) {
    const uint64_t a_bits = bits_of(a);
    const uint64_t b_bits = bits_of(b);
    const uint32_t a_exponent = uint32_t((a_bits >> 52) & 0x7FF);
    const uint32_t b_exponent = uint32_t((b_bits >> 52) & 0x7FF);
    if (a_exponent == 0 || a_exponent == 0x7FF || b_exponent == 0 || b_exponent == 0x7FF) return std::fmod(a, b);
    const uint64_t sign_bit = a_bits & 0x8000000000000000ull;
    const uint64_t magnitude_mask = 0x7FFFFFFFFFFFFFFFull;
    if (a_exponent < b_exponent) return a;                    // |a| < |b|
    const uint32_t gap = a_exponent - b_exponent;
    if (gap > 64) return std::fmod(a, b);
    double r = as_f64(a_bits & magnitude_mask);
    // t = |b| * 2^gap by adding to the exponent field (both normal, a's exponent bounds the sum, so no overflow).
    double t = as_f64((b_bits & magnitude_mask) + (uint64_t(gap) << 52));
    for (uint32_t step = 0; step <= gap; ++step) {
        if (r >= t) r -= t;
        t *= 0.5;                                              // exact: t >= |b| before the halving at the last step too
    }
    return as_f64(bits_of(r) | sign_bit);
}

// FPREM: the remainder of ST0 / ST1 with the quotient truncated (C's fmod).
inline double x87_fprem(double a, double b) {
    return g_x87_ops && g_x87_ops->fprem ? g_x87_ops->fprem(a, b) : exact_fmod(a, b);
}
// FPREM1: the IEEE remainder, its quotient rounded to nearest. The XBE's code does not use it.
inline double x87_fprem1(double a, double b) {
    return std::remainder(a, b);
}
// FPREM's and FPREM1's condition bits: C2 clear (the remainder is complete), and the quotient's three low bits in C0
// (bit 2), C3 (bit 1) and C1 (bit 0). The quotient is truncated for FPREM and rounded to nearest for FPREM1.
inline uint16_t x87_remainder_status(uint16_t fsw, double a, double b, bool nearest) {
    // The quotient rounded by x87_round (round to nearest ties to even, or toward zero), which is std::nearbyint /
    // std::trunc without the library calls; an integral quotient below 2^31 has its low three bits in the int32.
    const double q = x87_round(a / b, nearest ? 0x027F : 0x0E7F);
    uint32_t low = 0;
    if (std::fabs(q) < kX87TwoTo31) low = uint32_t(int32_t(std::fabs(q))) & 7;
    else if (std::isfinite(q)) low = uint32_t(std::fmod(std::fabs(q), 8.0));
    uint16_t out = uint16_t(fsw & ~0x4700u);
    if (low & 4) out |= 0x0100;   // C0
    if (low & 2) out |= 0x4000;   // C3
    if (low & 1) out |= 0x0200;   // C1
    return out;
}

// --- The CRT's _ftol, inlined at its calls (spec M11-D6) ---------------------------------------------------------
// ST0 converted toward zero into EDX:EAX by the XBE's own _ftol (0x0017C3E8, MSVC 7's): it rounds with FISTP under the
// control word, then corrects by one when the rounding went away from zero. Everything it leaves is reproduced, since
// a caller may hold a value in a register it does not define and the game reads stack it never wrote: ECX (the
// correction's operand), and the bytes below the caller's ESP (the CALL's return address `ret`, EBP, and the floats
// and integer in its 16-byte-aligned frame). Its EBP and ESP come back as they were; its flags are dead after it.
inline void crt_ftol(double st0, uint32_t esp, uint32_t ret, uint32_t ebp, uint16_t control, uint32_t& eax,
                     uint32_t& ecx, uint32_t& edx) {
    uint32_t sp = esp - 4;
    store32(sp, ret);                                    // CALL
    sp -= 4;
    store32(sp, ebp);                                    // PUSH EBP
    const uint32_t frame = (sp - 0x20) & ~0xFu;          // SUB ESP, 20h; AND ESP, -16
    const float single = float(st0);
    store_f32(frame + 0x18, single);                     // FLD ST0; FST [ESP+18h]
    const int64_t rounded = x87_to_int<64>(st0, control);
    store64(frame + 0x10, uint64_t(rounded));            // FISTP qword [ESP+10h]
    const double back = x87_int64_to_double(rounded);    // FILD it back
    eax = uint32_t(uint64_t(rounded));
    const uint32_t high = uint32_t(uint64_t(rounded) >> 32);
    uint32_t sign = bits_of(single);                     // EDX = the float's bits
    if (eax == 0) {
        sign = high;                                     // 17C447: EDX = the high dword
        if ((high & 0x7FFFFFFF) == 0) {                  // 0, or the integer indefinite: nothing to correct
            store_f32(frame + 0x18, float(back));        // FSTP [ESP+18h] twice: the integer, then the argument
            store_f32(frame + 0x18, single);
            edx = high;
            return;
        }
    }
    const float difference = float(st0 - back);          // FSUBP, then FSTP [ESP]
    store_f32(frame, difference);
    uint64_t value = (uint64_t(high) << 32) | eax;
    if (int32_t(sign) >= 0) {
        // Positive: ECX = bits + 7FFFFFFFh carries when the difference is below -0, i.e. FISTP rounded up; SBB takes
        // the one back from EDX:EAX.
        const uint64_t sum = uint64_t(bits_of(difference)) + 0x7FFFFFFFu;
        ecx = uint32_t(sum);
        value -= sum >> 32;
    } else {
        // Negative: the same test on the difference with its sign flipped, and ADC adds the one.
        const uint64_t sum = uint64_t(bits_of(difference) ^ 0x80000000u) + 0x7FFFFFFFu;
        ecx = uint32_t(sum);
        value += sum >> 32;
    }
    eax = uint32_t(value);
    edx = uint32_t(value >> 32);
}

// --- String instructions with REP (M13-D3: guest memory only) ----------------------------------------------------
// The direction flag picks the step; the count is ECX, which ends at 0. Overlapping copies move one element at a
// time, as the original does, so a forward copy onto itself (rep movsd with EDI = ESI + 4: a fill) behaves alike.

template <int Size>
inline void rep_movs(uint32_t& esi, uint32_t& edi, uint32_t& ecx, uint32_t direction) {
    const int32_t step = direction ? -Size : Size;
    const uint32_t count = ecx;
    if (count != 0 && step > 0 && (edi + count * Size <= esi || esi + count * Size <= edi)) {
        // Disjoint and forward: one copy, then the registers as the loop leaves them.
        note_write(edi, count * Size);
        std::memcpy(host(edi), host(esi), size_t(count) * Size);
        esi += count * Size;
        edi += count * Size;
        ecx = 0;
        return;
    }
    for (; ecx != 0; --ecx) {
        uint8_t element[Size];
        std::memcpy(element, host(esi), Size);
        note_write(edi, Size);
        std::memcpy(host(edi), element, Size);
        esi += uint32_t(step);
        edi += uint32_t(step);
    }
}

template <int Size>
inline void rep_stos(uint32_t eax, uint32_t& edi, uint32_t& ecx, uint32_t direction) {
    // M13-D3/D11: a forward repeated-byte fill has the same bytes as memset.
    // Keep tracked writes on the element loop: callbacks observe old bytes
    // and may change the guest base or disable tracking between elements.
    // The conservative no-wrap guard leaves address rollover on that loop.
    if (!g_write_hook && !direction && ecx >= 16 && ecx <= (UINT32_MAX - edi) / Size) {
        const uint8_t byte = uint8_t(eax);
        const bool repeated = Size == 1 ||
            (Size == 2 && uint16_t(eax) == uint16_t(byte * 0x0101u)) ||
            (Size == 4 && eax == uint32_t(byte) * 0x01010101u);
        if (repeated) {
            const uint32_t bytes = ecx * Size;
            std::memset(host(edi), byte, bytes);
            edi += bytes;
            ecx = 0;
            return;
        }
    }
    const int32_t step = direction ? -Size : Size;
    for (; ecx != 0; --ecx) {
        note_write(edi, Size);
        std::memcpy(host(edi), &eax, Size);
        edi += uint32_t(step);
    }
}

}  // namespace game::recomp
