// The translation's x87 memory operands (game/recomp/ops.h: x87_f64, x87_fst_f32, x87_fst_f64) against the PC's own
// x87 (spec M13-D5): FLD m64, FST m32 and FSTP m64 run on the hardware with the game's control word and through the
// helpers, on every operand class where their flags are decided. x86 only, like every hybrid-host test: this is the
// x87 the original code runs on. FST m32's UE matches it exactly; FSTP m64's UE is the documented approximation.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "game/recomp/ops.h"

namespace rc = game::recomp;

namespace {

constexpr uint16_t kExceptionFlags = 0x003F;   // IE, DE, ZE, OE, UE, PE: the status word's sticky exception flags

// What the x87 does with one double: FLD m64, then FST m32, then FSTP m64, each instruction's own exception flags
// (FNCLEX between them, so each status word holds only the flags of the instruction before it).
struct OnTheX87 {
    uint32_t single;
    uint64_t wide;
    uint16_t load_flags;
    uint16_t single_flags;
    uint16_t wide_flags;
};

OnTheX87 load_and_store_on_the_x87(uint64_t operand) {
    // 0x027F: 53-bit precision, round to nearest, every exception masked, the game's control word (the CRT's
    // _controlfp(_PC_53), 0x0017DB1E). FNINIT leaves 0x037F, so the test thread's own word is saved and put back.
    uint16_t game_control = 0x027F, saved_control = 0;
    uint16_t load_status = 0, single_status = 0, wide_status = 0;
    float single = 0;
    double wide = 0;
    double input;
    std::memcpy(&input, &operand, 8);
    __asm {
        fnstcw saved_control
        fninit
        fldcw game_control
        fld qword ptr input
        fnstsw load_status
        fnclex
        fst dword ptr single
        fnstsw single_status
        fnclex
        fstp qword ptr wide
        fnstsw wide_status
        fnclex
        fldcw saved_control
    }
    OnTheX87 r;
    std::memcpy(&r.single, &single, 4);
    std::memcpy(&r.wide, &wide, 8);
    r.load_flags = uint16_t(load_status & kExceptionFlags);
    r.single_flags = uint16_t(single_status & kExceptionFlags);
    r.wide_flags = uint16_t(wide_status & kExceptionFlags);
    return r;
}

// FLD m64 a, FMUL m64 b, FNCLEX, FSTP m64: the flags of the store of a product, with the game's control word.
uint16_t store_product_on_the_x87(double a, double b, uint64_t& stored) {
    uint16_t game_control = 0x027F, saved_control = 0, status = 0;
    double wide = 0;
    __asm {
        fnstcw saved_control
        fninit
        fldcw game_control
        fld qword ptr a
        fmul qword ptr b
        fnclex
        fstp qword ptr wide
        fnstsw status
        fnclex
        fldcw saved_control
    }
    std::memcpy(&stored, &wide, 8);
    return uint16_t(status & kExceptionFlags);
}

double as_double(uint64_t bits) {
    double d;
    std::memcpy(&d, &bits, 8);
    return d;
}

// Every exponent with its fractions at the edges the helpers test, both signs; then pseudo-random patterns anywhere,
// below FLT_MIN's double (exponents 0x340-0x380, the floats' denormals and the values that round to them), in the
// last 2^-150 below FLT_MIN (where tininess before and after rounding differ) and among the double denormals.
std::vector<uint64_t> operands() {
    std::vector<uint64_t> out;
    const uint64_t fractions[] = {0, 1, 2, 0x000000000FFFFFFFull, 0x0000000010000000ull, 0x0000000020000000ull,
                                  0x0007FFFFFFFFFFFFull, 0x0008000000000000ull, 0x0008000000000001ull,
                                  0x000FFFFFE0000000ull, 0x000FFFFFEFFFFFFFull, 0x000FFFFFF0000000ull,
                                  0x000FFFFFF0000001ull, 0x000FFFFFFFFFFFFEull, 0x000FFFFFFFFFFFFFull,
                                  0x00023456789ABCDEull};
    for (uint64_t sign = 0; sign < 2; ++sign)
        for (uint64_t exponent = 0; exponent < 0x800; ++exponent)
            for (uint64_t fraction : fractions) out.push_back((sign << 63) | (exponent << 52) | fraction);
    uint64_t x = 0x9E3779B97F4A7C15ull;   // xorshift64*'s state, seeded with splitmix64's increment
    for (int i = 0; i < 50000; ++i) {
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        const uint64_t r = x * 0x2545F4914F6CDD1Dull;
        out.push_back(r);
        out.push_back((r & 0x800FFFFFFFFFFFFFull) | (uint64_t(0x340 + (r >> 52) % 0x41) << 52));
        out.push_back((r & 0x8000000000000000ull) | (0x380FFFFFE0000000ull + (r & 0x1FFFFFFFull)));
        out.push_back(r & 0x800FFFFFFFFFFFFFull);
    }
    return out;
}

bool is_double_denormal(uint64_t bits) {
    const uint64_t magnitude = bits & 0x7FFFFFFFFFFFFFFFull;
    return magnitude != 0 && magnitude < 0x0010000000000000ull;
}

}  // namespace

TEST_CASE("x87 on the hardware: FLD m64 and FST m32 set DE and UE, and store, as x87_f64 and x87_fst_f32 do") {
    // UE on FST m32 is tininess after rounding (Intel SDM vol. 1, 4.9.1.5): 2^-126 - 2^-151 and every value above it
    // rounds to FLT_MIN with 24 bits and an unbounded exponent, so it is not tiny, though stored as a denormal it may
    // round. PE is not compared: the translation reports it always (spec M13-D5).
    size_t compared = 0, mismatches = 0;
    for (uint64_t operand : operands()) {
        const OnTheX87 x87 = load_and_store_on_the_x87(operand);
        rc::Cpu load;
        const double value = rc::x87_f64(load, operand);
        rc::Cpu store;
        const float single = rc::x87_fst_f32(store, value);
        ++compared;
        const bool same = (x87.load_flags & rc::kX87Denormal) == (load.x87_status & rc::kX87Denormal) &&
                          (x87.single_flags & rc::kX87Underflow) == (store.x87_status & rc::kX87Underflow) &&
                          x87.single == rc::bits_of(single) && x87.wide == rc::bits_of(value);
        if (!same && ++mismatches <= 8) {
            char text[160];
            std::snprintf(text, sizeof text,
                          "operand %016llx: x87 load %02x store %02x single %08x, translation load %02x store %02x "
                          "single %08x",
                          static_cast<unsigned long long>(operand), unsigned(x87.load_flags),
                          unsigned(x87.single_flags), unsigned(x87.single), unsigned(load.x87_status),
                          unsigned(store.x87_status), unsigned(rc::bits_of(single)));
            FAIL_CHECK(text);
        }
    }
    CHECK(compared > 200000);
    CHECK(mismatches == 0);
}

TEST_CASE("x87 on the hardware: FSTP m64 sets UE only when it rounds; x87_fst_f64 sets it for every denormal double") {
    // The documented deviation (spec M13-D5): the x87 register's 15-bit exponent holds a denormal double's value
    // exactly, so storing a loaded denormal back is exact and sets no UE (FLD m64 sets DE), and only a result the store
    // must round into the denormal range sets it. The translation's value is already a double, which cannot show
    // whether the x87's value was exact: x87_fst_f64 sets UE for every denormal double. Everywhere else they agree.
    size_t denormal_copies = 0, other_differences = 0;
    for (uint64_t operand : operands()) {
        const OnTheX87 x87 = load_and_store_on_the_x87(operand);
        rc::Cpu load;
        const double value = rc::x87_f64(load, operand);
        rc::Cpu wide;
        const double stored = rc::x87_fst_f64(wide, value);
        CHECK(rc::bits_of(stored) == x87.wide);
        const bool x87_underflow = (x87.wide_flags & rc::kX87Underflow) != 0;
        const bool rule_underflow = (wide.x87_status & rc::kX87Underflow) != 0;
        if (is_double_denormal(operand)) {
            if (!x87_underflow && rule_underflow) ++denormal_copies;
            else ++other_differences;
        } else if (x87_underflow != rule_underflow) {
            ++other_differences;
        }
    }
    CHECK(denormal_copies > 50000);
    CHECK(other_differences == 0);

    // A product: 2^-1000 * 2^-60 is exactly 2^-1060, a denormal double, so the x87's store sets nothing; with one more
    // bit in the first factor the product needs 2^-1112, which the double's denormal range cannot hold, so the store
    // rounds and sets UE and PE. The translation stores the same double in both cases and sets UE in both.
    uint64_t exact_bits = 0, inexact_bits = 0;
    const double two_to_minus_1000 = as_double(0x0170000000000000ull);
    const double two_to_minus_60 = as_double(0x3C30000000000000ull);
    const double just_above = as_double(0x0170000000000001ull);   // (1 + 2^-52) * 2^-1000
    CHECK(store_product_on_the_x87(two_to_minus_1000, two_to_minus_60, exact_bits) == 0x0000);
    CHECK(store_product_on_the_x87(just_above, two_to_minus_60, inexact_bits) == (rc::kX87Underflow | 0x0020));
    rc::Cpu exact, inexact;
    CHECK(rc::bits_of(rc::x87_fst_f64(exact, rc::x87_multiply(two_to_minus_1000, two_to_minus_60))) == exact_bits);
    CHECK(rc::bits_of(rc::x87_fst_f64(inexact, rc::x87_multiply(just_above, two_to_minus_60))) == inexact_bits);
    CHECK(exact.x87_status == rc::kX87Underflow);     // one flag more than the x87
    CHECK(inexact.x87_status == rc::kX87Underflow);   // as the x87
}
