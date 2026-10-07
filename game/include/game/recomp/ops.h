#pragma once
// Operations the translated code calls instead of writing them out at every site (spec M13-D4..D7): the ones with
// several outcomes (division, x87 rounding and comparison), the string instructions, and the x87 transcendentals,
// which go through hooks so the hybrid host can run the exact x87 instruction (M10-D2).
#include <cmath>
#include <cstdint>

#include "game/recomp/cpu.h"

namespace game::recomp {

// --- Division (DIV, IDIV) ----------------------------------------------------------------------------------------
// x86 raises #DE on a zero divisor or a quotient that does not fit; the game's code never does, so either stops.

inline void div32(uint32_t& eax, uint32_t& edx, uint32_t divisor, uint32_t at) {
    const uint64_t dividend = (uint64_t(edx) << 32) | eax;
    if (divisor == 0) stop(at, "DIV by zero");
    const uint64_t q = dividend / divisor;
    if (q > 0xFFFFFFFFu) stop(at, "DIV quotient overflow");
    eax = uint32_t(q);
    edx = uint32_t(dividend % divisor);
}

inline void idiv32(uint32_t& eax, uint32_t& edx, uint32_t divisor, uint32_t at) {
    const int64_t dividend = int64_t((uint64_t(edx) << 32) | eax);
    const int32_t d = int32_t(divisor);
    if (d == 0) stop(at, "IDIV by zero");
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

// The rounding the control word's RC field (bits 10-11) selects: 0 nearest (ties to even), 1 down, 2 up, 3 toward 0.
inline double x87_round(double v, uint16_t control) {
    switch ((control >> 10) & 3) {
        case 0: return std::nearbyint(v);   // the default environment rounds to nearest even
        case 1: return std::floor(v);
        case 2: return std::ceil(v);
        default: return std::trunc(v);
    }
}

// FIST/FISTP to `Bits` bits: the rounded value, or the integer indefinite (only the sign bit) when it is NaN or out
// of range, as the x87 stores with the invalid exception masked.
template <int Bits>
inline int64_t x87_to_int(double v, uint16_t control) {
    const double r = x87_round(v, control);
    const double limit = std::ldexp(1.0, Bits - 1);
    if (!(r >= -limit && r < limit)) return int64_t(uint64_t(1) << (Bits - 1));   // its low Bits bits: 0x80..0
    return int64_t(r);
}
template <>
inline int64_t x87_to_int<64>(double v, uint16_t control) {
    const double r = x87_round(v, control);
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

// FNSTSW: the condition bits with the stack's TOP field (bits 11-13), which a stack of `depth` values puts at
// (8 - depth) mod 8.
inline uint16_t x87_status_word(uint16_t conditions, uint32_t depth) {
    return uint16_t(conditions | (((8 - depth) & 7) << 11));
}

// The x87's transcendental and remainder instructions. A null hook runs the portable body (std::); the hybrid host
// installs bodies that run the instruction itself (game/hybrid/src/x87_exact.cpp), so A/B compares bit for bit there.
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
// FPREM: the remainder of ST0 / ST1 with the quotient truncated (C's fmod).
inline double x87_fprem(double a, double b) {
    return g_x87_ops && g_x87_ops->fprem ? g_x87_ops->fprem(a, b) : std::fmod(a, b);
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
    const int32_t step = direction ? -Size : Size;
    for (; ecx != 0; --ecx) {
        note_write(edi, Size);
        std::memcpy(host(edi), &eax, Size);
        edi += uint32_t(step);
    }
}

}  // namespace game::recomp
