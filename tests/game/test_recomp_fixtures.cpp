// The recompiler end to end (spec M13 §2.1 criterion 4): hand-assembled x86 functions (tests/recomp/fixtures.py),
// translated by tools/recomp into tests/recomp/generated/, run on a guest-memory buffer. Each case states what the
// original instructions compute and checks the translation computes the same, through the native call protocol
// (a pushed return address, C++ calls).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "recomp_generated.h"

namespace rc = game::recomp;
namespace gen = game::recomp::fixtures;

namespace {

constexpr xmem::GuestAddr kLow = 0x00010000;
constexpr xmem::GuestAddr kData = 0x00030000;   // the tests' arrays
constexpr xmem::GuestAddr kStackTop = 0x00080000;
constexpr uint32_t kReturn = 0xDEADBEEF;        // the caller's return address the call pushes

// A guest thread for one call: the stack, the arguments pushed right to left, and the return address on top.
struct Call {
    test_support::GuestMemory memory{kLow, kStackTop + 0x100};
    rc::Cpu c;

    explicit Call(std::initializer_list<uint32_t> args) {
        c.esp = kStackTop;
        const uint32_t* first = args.begin();
        for (size_t i = args.size(); i > 0; --i) push(first[i - 1]);
        push(kReturn);
    }
    void push(uint32_t v) {
        c.esp -= 4;
        memory.at<uint32_t>(c.esp) = v;
    }
    // ESP after the function returned, relative to its value before the call pushed the return address.
    int32_t popped(size_t args) const { return int32_t(c.esp - (kStackTop - 4 * uint32_t(args))); }
};

uint32_t as_bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace

TEST_CASE("recomp: ADD of two stack arguments, RET with cdecl's caller cleanup") {
    Call call({40, 2});
    gen::f_00011000(call.c);
    CHECK(call.c.eax == 42u);
    CHECK(call.popped(2) == 0);   // RET popped only the return address
}

TEST_CASE("recomp: CMP then SETL and SETB give the signed and the unsigned order") {
    Call a({uint32_t(-1), 1});
    gen::f_00011100(a.c);
    CHECK(a.c.eax == 1u);   // -1 < 1 signed
    CHECK(a.c.edx == 0u);   // 0xFFFFFFFF > 1 unsigned
    Call b({3, 7});
    gen::f_00011100(b.c);
    CHECK(b.c.eax == 1u);
    CHECK(b.c.edx == 1u);
}

TEST_CASE("recomp: a counted loop over memory, and stdcall's RET 8") {
    Call call({kData, 4});
    for (uint32_t i = 0; i < 4; ++i) call.memory.at<uint32_t>(kData + 4 * i) = 10 * (i + 1);
    gen::f_00011200(call.c);
    CHECK(call.c.eax == 100u);
    CHECK(call.popped(2) == 8);   // the callee popped its two arguments
    Call none({kData, 0});
    gen::f_00011200(none.c);
    CHECK(none.c.eax == 0u);      // the zero-count path
}

TEST_CASE("recomp: a call to another translated function, with the arguments it pushes") {
    Call call({20, 1});
    gen::f_00011300(call.c);
    CHECK(call.c.eax == 42u);
    // The call pushed the original's own return address (0x0001130D) where the callee's frame was.
    CHECK(call.memory.dword(kStackTop - 4 * 2 - 4 - 12) == 0x0001130Du);
}

TEST_CASE("recomp: an x87 result crosses the call in ST0, and the caller stores it") {
    Call call({kData, kData + 0x40});
    call.memory.at<float>(kData) = 1.5f;
    call.memory.at<float>(kData + 4) = 3.0f;
    call.memory.at<float>(kData + 8) = 0.25f;
    gen::f_00011500(call.c);
    CHECK(call.memory.at<float>(kData + 0x40) == 4.75f);
    // The product stays in the x87 (a double at 53 bits) until the add: 4097 * 4097 = 16785409 needs 25 bits, so in
    // float it would round to 16785408 and the sum be 0; the original's sum is 1.
    Call wide({kData, kData + 0x40});
    wide.memory.at<float>(kData) = 4097.0f;
    wide.memory.at<float>(kData + 4) = 4097.0f;
    wide.memory.at<float>(kData + 8) = -16785408.0f;
    gen::f_00011500(wide.c);
    CHECK(wide.memory.at<float>(kData + 0x40) == 1.0f);
}

TEST_CASE("recomp: FCOMP, FNSTSW AX and TEST AH map the x87 comparison onto the integer flags") {
    Call greater({as_bits(2.0f), as_bits(1.0f)});
    gen::f_00011600(greater.c);
    CHECK(greater.c.eax == 1u);
    Call equal({as_bits(1.0f), as_bits(1.0f)});
    gen::f_00011600(equal.c);
    CHECK(equal.c.eax == 0u);
    Call less({as_bits(-1.0f), as_bits(1.0f)});
    gen::f_00011600(less.c);
    CHECK(less.c.eax == 0u);
    const uint32_t nan_bits = 0x7FC00000u;   // a quiet NaN
    Call unordered({nan_bits, as_bits(1.0f)});
    gen::f_00011600(unordered.c);
    CHECK(unordered.c.eax == 0u);   // C3 C2 C0 all set: TEST AH, 0x41 is nonzero
}

TEST_CASE("recomp: MOVSS, MULSS and ADDSS, each rounded to float") {
    Call call({kData, kData + 0x10, kData + 0x20});
    call.memory.at<float>(kData) = 1.0f + 1.0f / 4096;
    call.memory.at<float>(kData + 4) = 3.0f;
    call.memory.at<float>(kData + 0x10) = 1.0f + 1.0f / 4096;
    call.memory.at<float>(kData + 0x14) = -1.0f;
    gen::f_00011700(call.c);
    // (1 + 2^-12)^2 rounds to float before the add: 1 + 2^-11 + 2^-24 is a tie between floats, to even 1 + 2^-11.
    const float square = (1.0f + 1.0f / 4096) * (1.0f + 1.0f / 4096);
    CHECK(call.memory.at<float>(kData + 0x20) == square - 3.0f);
}

TEST_CASE("recomp: a jump table becomes a switch over the function's labels") {
    for (uint32_t x = 0; x < 5; ++x) {
        Call call({x});
        call.memory.at<uint32_t>(0x00020000) = 0x00011810;
        call.memory.at<uint32_t>(0x00020004) = 0x00011816;
        call.memory.at<uint32_t>(0x00020008) = 0x0001181C;
        gen::f_00011800(call.c);
        const uint32_t expected[] = {10, 20, 30, 0, 0};
        CHECK(call.c.eax == expected[x]);
    }
}

TEST_CASE("recomp: REP MOVSD copies forward and leaves ESI, EDI and ECX as the loop does") {
    Call call({kData + 0x100, kData, 3});
    for (uint32_t i = 0; i < 3; ++i) call.memory.at<uint32_t>(kData + 4 * i) = 0x11111111u * (i + 1);
    call.c.esi = 0x5E5E5E5Eu;
    call.c.edi = 0xD1D1D1D1u;
    gen::f_00011900(call.c);
    for (uint32_t i = 0; i < 3; ++i) CHECK(call.memory.at<uint32_t>(kData + 0x100 + 4 * i) == 0x11111111u * (i + 1));
    CHECK(call.c.ecx == 0u);
    CHECK(call.c.esi == 0x5E5E5E5Eu);   // restored by the POPs
    CHECK(call.c.edi == 0xD1D1D1D1u);
}

TEST_CASE("recomp: a shift by CL of 0 leaves the flags of the instruction before") {
    Call zero({0x10, 0});
    gen::f_00011A00(zero.c);
    CHECK(zero.c.eax == 0x10u);
    CHECK(zero.c.edx == 1u);   // ZF still from CMP EAX, EAX
    Call four({0x10, 4});
    gen::f_00011A00(four.c);
    CHECK(four.c.eax == 0x100u);
    CHECK(four.c.edx == 0u);
    Call out({0x80000000u, 1});
    gen::f_00011A00(out.c);
    CHECK(out.c.eax == 0u);
    CHECK(out.c.edx == 1u);
}

TEST_CASE("recomp: IMUL's overflow flag") {
    Call fits({1000});
    gen::f_00011B00(fits.c);
    CHECK(fits.c.eax == 1000000u);
    Call overflows({5000000});
    gen::f_00011B00(overflows.c);
    CHECK(overflows.c.eax == 0xFFFFFFFFu);
}

TEST_CASE("recomp: DIV leaves the quotient in EAX and the remainder in EDX") {
    Call call({1000003, 10});
    gen::f_00011C00(call.c);
    CHECK(call.c.eax == 100000u);
    CHECK(call.c.edx == 3u);
}

TEST_CASE("recomp: a call of the CRT's _ftol is inlined with everything the CRT's own leaves") {
    // -2.75: FISTP rounds to -3, the difference -2.75 - -3 = 0.25 has its sign flipped (0xBE800000) and 7FFFFFFFh
    // added, which carries, and ADC brings -3 back to -2. ECX keeps the sum's low dword.
    Call call({kData});
    call.memory.at<float>(kData) = -2.75f;
    call.c.ebp = 0x0BADF00Du;
    gen::f_00011D00(call.c);
    CHECK(call.c.eax == uint32_t(-2));
    CHECK(call.c.edx == 0xFFFFFFFFu);
    CHECK(call.c.ecx == 0x3E7FFFFFu);
    CHECK(call.c.ebp == 0x0BADF00Du);
    // The stack below the CALL (ESP = kStackTop - 8 there): its return address, EBP, and the 16-byte-aligned frame
    // (kStackTop - 8 - 8 - 20h, rounded down to 16) with the argument as a float, the rounded integer and the
    // difference.
    const xmem::GuestAddr call_esp = kStackTop - 8;
    CHECK(call.memory.at<uint32_t>(call_esp - 4) == 0x00011D0Bu);
    CHECK(call.memory.at<uint32_t>(call_esp - 8) == 0x0BADF00Du);
    const xmem::GuestAddr frame = (call_esp - 8 - 0x20) & ~0xFu;
    CHECK(call.memory.at<float>(frame + 0x18) == -2.75f);
    CHECK(call.memory.at<int64_t>(frame + 0x10) == -3);
    CHECK(call.memory.at<float>(frame) == 0.25f);
    // 1.5 * 2^32 is an integer: nothing to correct, and the high dword is 1.
    Call big({kData});
    big.memory.at<float>(kData) = 6442450944.0f;
    gen::f_00011D00(big.c);
    CHECK(big.c.eax == 0x80000000u);
    CHECK(big.c.edx == 1u);
    CHECK(big.c.ecx == 0x7FFFFFFFu);
    // 0.5 rounds to 0 (to even): the low dword is 0 and so is the high one's magnitude, so ECX is left alone.
    Call zero({kData});
    zero.memory.at<float>(kData) = 0.5f;
    zero.c.ecx = 0x12345678u;
    gen::f_00011D00(zero.c);
    CHECK(zero.c.eax == 0u);
    CHECK(zero.c.edx == 0u);
    CHECK(zero.c.ecx == 0x12345678u);
}

TEST_CASE("recomp: flags cross a jump into another function's entry in Cpu::eflags") {
    Call less({3});
    gen::f_00011E00(less.c);
    CHECK(less.c.eax == 1u);
    Call more({9});
    gen::f_00011E00(more.c);
    CHECK(more.c.eax == 0u);
    Call negative({uint32_t(-4)});
    gen::f_00011E00(negative.c);
    CHECK(negative.c.eax == 1u);
}

TEST_CASE("recomp: CDQ, XOR and SUB compute an absolute value") {
    Call call({uint32_t(-12345)});
    gen::f_00011F00(call.c);
    CHECK(call.c.eax == 12345u);
    CHECK(call.c.edx == 0xFFFFFFFFu);
}

TEST_CASE("recomp: LOCK XADD under the runtime's atomic section") {
    Call call({kData});
    call.memory.at<uint32_t>(kData) = 41;
    gen::f_00012000(call.c);
    CHECK(call.c.eax == 42u);
    CHECK(call.memory.at<uint32_t>(kData) == 42u);
}

TEST_CASE("recomp: fs:[0] is the thread's TIB (its exception list), every other fs: offset its KPCR") {
    Call call({});
    call.c.tib_base = kData;
    call.c.fs_base = kData + 0x100;
    call.memory.at<uint32_t>(kData) = 0xE11E11E1u;
    call.memory.at<uint32_t>(kData + 0x100 + 0x28) = 0x7EAD7EADu;
    gen::f_00012100(call.c);
    CHECK(call.c.eax == 0xE11E11E1u);
    CHECK(call.c.ecx == 0x7EAD7EADu);
}

TEST_CASE("recomp: FNSTSW reports PE always, and DE once an operand was a denormal (game/recomp/ops.h)") {
    // One value on the stack: TOP is 7 (0x3800).
    Call normal({kData});
    normal.memory.at<float>(kData) = 1.0f;
    gen::f_00012200(normal.c);
    CHECK((normal.c.eax & 0xFFFFu) == 0x3820u);
    Call tiny({kData});
    tiny.memory.at<uint32_t>(kData) = 0x00000001u;   // the smallest denormal float
    gen::f_00012200(tiny.c);
    CHECK((tiny.c.eax & 0xFFFFu) == 0x3822u);
    CHECK((tiny.c.x87_status & game::recomp::kX87Denormal) != 0);   // sticky: it stays for later FNSTSWs
}

TEST_CASE("recomp: a value the caller keeps on the x87 stack stays under a callee's result (dynamic stacks)") {
    Call call({kData});
    call.memory.at<float>(kData) = 1.5f;
    call.memory.at<float>(kData + 4) = 2.25f;
    gen::f_00012380(call.c);
    CHECK(call.memory.at<float>(kData + 8) == 4.5f);    // the callee's result, on top
    CHECK(call.memory.at<float>(kData + 12) == 1.5f);   // the caller's value, still under it
    CHECK(call.c.st_top == 0u);
}

TEST_CASE("recomp: the dispatch table finds every entry point for indirect calls") {
    gen::register_translation();
    CHECK(rc::find_function(0x00011000) == &gen::f_00011000);
    CHECK(rc::find_function(0x00011E80) == &gen::f_00011E80);
    CHECK(rc::find_function(0x00011001) == nullptr);
}
