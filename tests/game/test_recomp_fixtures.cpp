// The recompiler end to end (spec M13 §2.1 criterion 4): hand-assembled x86 functions (tests/recomp/fixtures.py),
// translated by tools/recomp into tests/recomp/generated/, run on a guest-memory buffer. Each case states what the
// original instructions compute and checks the translation computes the same, through the native call protocol
// (a pushed return address, C++ calls).
#include <doctest/doctest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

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

TEST_CASE("recomp: dword stores retain before-write hooks and exact unaligned bytes") {
    Call call({});
    struct RestoreHook {
        rc::WriteHook saved = rc::g_write_hook;
        ~RestoreHook() { rc::g_write_hook = saved; }
    } restore;
    static uint32_t calls, address, size, prior;
    const auto observe = +[](uint32_t a, uint32_t bytes) {
        ++calls; address = a; size = bytes; prior = rc::load32(a);
    };
    for (uint32_t offset = 0; offset < 8; ++offset) {
        for (uint32_t value : {0u, 0xFFFFFFFFu, 0x80000000u, 0x7FC00042u}) {
            auto* bytes = xmem::host<uint8_t>(kData);
            std::memset(bytes, 0x5A, 32);
            calls = 0;
            rc::g_write_hook = observe;
            rc::store32(kData + offset, value);
            CHECK(calls == 1);
            CHECK(address == kData + offset);
            CHECK(size == 4);
            CHECK(prior == 0x5A5A5A5Au);
            CHECK(rc::load32(kData + offset) == value);
            rc::g_write_hook = nullptr;
            rc::store32(kData + offset, ~value);
            CHECK(calls == 1);
            CHECK(rc::load32(kData + offset) == ~value);
            for (uint32_t i = 0; i < 32; ++i)
                if (i < offset || i >= offset + 4) CHECK(bytes[i] == 0x5A);
        }
    }
}

TEST_CASE("recomp: dword tracking resolves the guest base after its callback") {
    Call call({});
    struct Restore {
        uintptr_t base = xmem::base();
        rc::WriteHook hook = rc::g_write_hook;
        ~Restore() { xmem::set_base(base); rc::g_write_hook = hook; }
    } restore;
    std::array<uint8_t,32> destination;
    destination.fill(0x7E);
    static uintptr_t next_base;
    next_base = reinterpret_cast<uintptr_t>(destination.data()) - kData;
    auto* original = xmem::host<uint8_t>(kData);
    std::memset(original,0x5A,32);
    rc::g_write_hook = +[](uint32_t, uint32_t) { xmem::set_base(next_base); };
    rc::store32(kData+3,0x7FC00042u);
    uint32_t written;
    std::memcpy(&written,destination.data()+3,4);
    CHECK(written == 0x7FC00042u);
    for (size_t i=0;i<destination.size();++i) {
        CHECK(original[i] == 0x5A);
        if (i<3 || i>=7) CHECK(destination[i] == 0x7E);
    }
}

TEST_CASE("recomp: REP stores preserve raw bytes, direction, registers and before-write callbacks") {
    Call call({});
    struct RestoreHook {
        rc::WriteHook saved = rc::g_write_hook;
        ~RestoreHook() { rc::g_write_hook = saved; }
    } restore;
    struct Write { uint32_t address, size, before; };
    static std::array<Write, 65> writes;
    static size_t written;
    const auto observe = +[](uint32_t address, uint32_t size) {
        auto& record = writes[written++];
        record = {address, size, 0};
        std::memcpy(&record.before, rc::host(address), size);
    };
    for (uint32_t size : {1u, 2u, 4u})
        for (uint32_t count : {0u, 1u, 15u, 16u, 17u, 65u})
            for (uint32_t value : {0u, 0xFFFFFFFFu, 0x55555555u, 0xABCDABCDu, 0x12345678u})
                for (uint32_t alignment : {0u, 1u, 3u})
                    for (uint32_t direction : {0u, 1u})
                        for (bool tracked : {false, true}) {
                            auto* bytes = rc::host(kData);
                            std::memset(bytes, 0x5A, 512);
                            std::array<uint8_t, 512> expected;
                            expected.fill(0x5A);
                            const uint32_t first = 32 + alignment;
                            for (uint32_t element = 0; element < count; ++element)
                                for (uint32_t lane = 0; lane < size; ++lane)
                                    expected[first + element * size + lane] = uint8_t(value >> (lane * 8));
                            const uint32_t start = kData + first + (direction && count ? (count - 1) * size : 0);
                            uint32_t destination = start, remaining = count;
                            written = 0;
                            rc::g_write_hook = tracked ? observe : nullptr;
                            if (size == 1) rc::rep_stos<1>(value, destination, remaining, direction);
                            else if (size == 2) rc::rep_stos<2>(value, destination, remaining, direction);
                            else rc::rep_stos<4>(value, destination, remaining, direction);
                            CHECK(std::memcmp(bytes, expected.data(), expected.size()) == 0);
                            CHECK(remaining == 0);
                            CHECK(destination == start + (direction ? 0u - count * size : count * size));
                            REQUIRE(written == (tracked ? count : 0));
                            for (size_t i = 0; i < written; ++i) {
                                CHECK(writes[i].address == start + (direction ? 0u - uint32_t(i) * size : uint32_t(i) * size));
                                CHECK(writes[i].size == size);
                                CHECK(writes[i].before == (size == 1 ? 0x5Au : size == 2 ? 0x5A5Au : 0x5A5A5A5Au));
                            }
                        }
}

TEST_CASE("recomp: REP tracking can move the guest base and disable later callbacks") {
    Call call({});
    struct Restore {
        uintptr_t base = xmem::base();
        rc::WriteHook hook = rc::g_write_hook;
        ~Restore() { xmem::set_base(base); rc::g_write_hook = hook; }
    } restore;
    std::array<uint8_t, 128> destination;
    destination.fill(0x7E);
    static uintptr_t next_base;
    static unsigned callbacks;
    next_base = reinterpret_cast<uintptr_t>(destination.data()) - kData;
    auto* original = rc::host(kData);
    std::memset(original, 0x5A, destination.size());
    callbacks = 0;
    rc::g_write_hook = +[](uint32_t, uint32_t) {
        ++callbacks;
        xmem::set_base(next_base);
        rc::g_write_hook = nullptr;
    };
    uint32_t address = kData + 3, count = 16;
    rc::rep_stos<4>(0x55555555u, address, count, 0);
    CHECK(callbacks == 1);
    CHECK(address == kData + 67);
    CHECK(count == 0);
    for (size_t i = 0; i < destination.size(); ++i) {
        CHECK(original[i] == 0x5A);
        CHECK(destination[i] == (i >= 3 && i < 67 ? 0x55 : 0x7E));
    }
}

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

// Spec M16-D9. This file builds twice: in jsrf_tests over TrackedMemory, as the hybrid host's translation is built,
// and in jsrf_recomp_direct_tests over DirectMemory, as a native build's is. Every other case here must pass in both;
// only who sees the translation's own stores differs.
TEST_CASE("recomp: a translation's stores reach the write hook only through TrackedMemory") {
    Call call({20, 1});
    struct RestoreHook {
        rc::WriteHook saved = rc::g_write_hook;
        ~RestoreHook() { rc::g_write_hook = saved; }
    } restore;
    static unsigned stores;
    stores = 0;
    rc::g_write_hook = +[](uint32_t, uint32_t) { ++stores; };
    gen::f_00011300(call.c);   // pushes two arguments and a return address, then the callee runs
    rc::g_write_hook = nullptr;
    CHECK(call.c.eax == 42u);
    CHECK(call.memory.dword(kStackTop - 4 * 2 - 4 - 12) == 0x0001130Du);   // the same bytes either way
#if defined(JSRF_RECOMP_DIRECT_MEMORY)
    CHECK(stores == 0);
#else
    CHECK(stores == 3);
#endif
}

namespace {
// Stands in for add_args (cdecl int(int a, int b)) as an override: a * b, popping only the return address.
void multiply_args(rc::Cpu& c) {
    c.eax = rc::load32(c.esp + 4) * rc::load32(c.esp + 8);
    c.esp += 4;
}
}  // namespace

TEST_CASE("recomp: an override takes a translation's place for direct and indirect calls (spec M14-D11)") {
    gen::register_translation();
    REQUIRE(rc::set_override(0x00011000, &multiply_args));
    CHECK(rc::find_function(0x00011000) == &multiply_args);
    {
        Call call({20, 1});
        gen::f_00011300(call.c);   // double_sum calls add_args directly: through its slot, so the override runs
        CHECK(call.c.eax == 40u);  // (20 * 1) * 2
    }
    REQUIRE(rc::set_override(0x00011000, nullptr));   // the translation again
    CHECK(rc::find_function(0x00011000) == &gen::f_00011000);
    {
        Call call({20, 1});
        gen::f_00011300(call.c);
        CHECK(call.c.eax == 42u);
    }
    CHECK_FALSE(rc::set_override(0x00011001, &multiply_args));   // no entry there
}

TEST_CASE("recomp: the dispatch table says what each function's RET pops, which an override must pop too") {
    gen::register_translation();
    CHECK(rc::original_ret_bytes(0x00011000) == 0u);              // add_args: RET
    CHECK(rc::original_ret_bytes(0x00011200) == 8u);              // sum_dwords: RET 8
    CHECK(rc::original_ret_bytes(0x00011001) == rc::kRetUnknown); // no entry there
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

TEST_CASE("recomp: masked x87 invalid arithmetic returns negative indefinite") {
    // Model VFP's positive default NaN for numeric operands; x87's masked result is negative.
    const double arm_nan = rc::as_f64(0x7FF8000000000000ull);
    const double infinity = rc::as_f64(0x7FF0000000000000ull);
    CHECK(rc::bits_of(rc::x87_arithmetic_result(arm_nan, 0.0, infinity)) == 0xFFF8000000000000ull);
    CHECK(rc::bits_of(rc::x87_arithmetic_result(-0.0, -0.0, 1.0)) == 0x8000000000000000ull);
    // This helper corrects newly invalid results; existing operand NaNs keep their hardware result.
    CHECK(rc::bits_of(rc::x87_arithmetic_result(arm_nan, arm_nan, 1.0)) == 0x7FF8000000000000ull);
    Call call({kData, kData + 0x40});
    call.memory.at<float>(kData) = 0.0f;
    call.memory.at<uint32_t>(kData + 4) = 0x7F800000;
    call.memory.at<float>(kData + 8) = 0.0f;
    gen::f_00011500(call.c);
    CHECK(call.memory.at<uint32_t>(kData + 0x40) == 0xFFC00000);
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

TEST_CASE("recomp: SSE dot product preserves denormals and invalid-operation NaN bits") {
    Call call({kData, kData + 0x10, kData + 0x20});
    SUBCASE("denormal input") {
        call.memory.at<uint32_t>(kData) = 0x800030A6;
        call.memory.at<float>(kData + 4) = 0.0f;
        call.memory.at<float>(kData + 0x10) = 1.0f;
        call.memory.at<float>(kData + 0x14) = 1.0f;
        gen::f_00011700(call.c);
        CHECK(call.memory.at<uint32_t>(kData + 0x20) == 0x800030A6);
    }
    SUBCASE("zero times infinity") {
        call.memory.at<float>(kData) = 0.0f;
        call.memory.at<float>(kData + 4) = 1.0f;
        call.memory.at<uint32_t>(kData + 0x10) = 0x7F800000;
        call.memory.at<float>(kData + 0x14) = 1.0f;
        gen::f_00011700(call.c);
        CHECK(call.memory.at<uint32_t>(kData + 0x20) == 0xFFC00000);
    }
    // MULSS xmm0, [ecx] and ADDSS xmm0, xmm1 with NaNs in both operands: SSE returns the first's (Intel SDM vol. 1,
    // 4.8.3.7), whichever order a host compiler gives the helpers' `a * b` and `a + b`. On the PC the helpers had kept
    // the raw hardware result, and dogenzaka_stage.txt's frame 11,459 showed x64 and x86 builds of the same translation
    // (0x001BAC00's MULPS and ADDPS) choosing different NaNs (notes/2026-10-18-recomp-table-coverage.md).
    SUBCASE("NaN in both operands") {
        call.memory.at<uint32_t>(kData) = 0x7FC00000;          // a.x: positive quiet NaN
        call.memory.at<uint32_t>(kData + 4) = 0xFFC00001;      // a.y: negative, with a payload
        call.memory.at<uint32_t>(kData + 0x10) = 0xFFC00000;   // b.x: FP indefinite
        call.memory.at<float>(kData + 0x14) = 1.0f;
        gen::f_00011700(call.c);
        CHECK(call.memory.at<uint32_t>(kData + 0x20) == 0x7FC00000);   // a.x * b.x is a.x's, and the sum keeps it
    }
}

TEST_CASE("recomp: MULPS and ADDPS keep SSE's NaN priority however the host compiles them (transform_rows)") {
    // out's x, y, z = (v.x * row0 + v.y * row1) + v.z * row2. The first part is the game's case at
    // dogenzaka_stage.txt's frame 11,459 (0x001BAC00): a vector of positive NaNs through a matrix of FP indefinite
    // gives the vector's NaN in every lane. In the second, x * row0 is row0's positive NaN, z * row2 row2's negative
    // one, and the last ADDPS keeps its first operand's.
    const xmem::GuestAddr v = kData, m = kData + 0x40, out = kData + 0x80;
    for (int part = 0; part < 2; ++part) {
        Call call({v, m, out});
        for (int lane = 0; lane < 4; ++lane) {
            call.memory.at<uint32_t>(m + 4 * lane) = part == 0 ? 0xFFC00000u : 0x7FC00000u;
            call.memory.at<uint32_t>(m + 0x10 + 4 * lane) = part == 0 ? 0xFFC00000u : as_bits(1.0f);
            call.memory.at<uint32_t>(m + 0x20 + 4 * lane) = 0xFFC00000u;
        }
        for (int i = 0; i < 3; ++i) call.memory.at<uint32_t>(v + 4 * i) = part == 0 ? 0x7FC00000u : as_bits(1.0f);
        gen::f_00013A00(call.c);
        INFO("part ", part);
        for (int i = 0; i < 3; ++i) CHECK(call.memory.at<uint32_t>(out + 4 * i) == 0x7FC00000u);
    }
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

// The jump tables of tests/recomp/fixtures.py (docs/superpowers/notes/2026-10-18-recomp-table-coverage.md). The
// translation reads each row from guest memory, as the original does, so each test writes its table there.
namespace {
void put_rows(Call& call, uint32_t address, std::initializer_list<uint32_t> rows) {
    for (uint32_t row : rows) {
        call.memory.at<uint32_t>(address) = row;
        address += 4;
    }
}
}  // namespace

TEST_CASE("recomp: a state dispatch with no bound check jumps through the live row, a new one by the dispatch table") {
    gen::register_translation();
    // state_dispatch (as 0x00100770): thiscall, jumps to the function of state [ecx+0x60]. Row 2 is zero.
    for (uint32_t state : {0u, 1u, 3u}) {
        Call call({});
        put_rows(call, 0x00020100, {0x00013040, 0x00013050, 0, 0x00013060});
        call.memory.at<uint32_t>(kData + 0x60) = state;
        call.c.ecx = kData;
        gen::f_00013000(call.c);
        const uint32_t expected[] = {10, 20, 0, 30};
        CHECK(call.c.eax == expected[state]);
        CHECK(call.popped(0) == 0);   // the state's RET popped the return address the dispatch's caller pushed
    }
    // The game may write its tables: state_d was in no row when translated, and is reached by the dispatch table.
    Call call({});
    put_rows(call, 0x00020100, {0x00013040, 0x00013070, 0, 0x00013060});
    call.memory.at<uint32_t>(kData + 0x60) = 1;
    call.c.ecx = kData;
    gen::f_00013000(call.c);
    CHECK(call.c.eax == 40u);
    CHECK(call.popped(0) == 0);
}

TEST_CASE("recomp: JAE's bound gives every row, marked or not, and a row outside the function is its own function") {
    for (uint32_t x = 0; x < 5; ++x) {
        Call call({x});
        put_rows(call, 0x00020120, {0x00013110, 0x00013116, 0x00013180});
        gen::f_00013100(call.c);
        const uint32_t expected[] = {11, 12, 13, 0, 0};   // 13: outside_case, past the function's end
        CHECK(call.c.eax == expected[x]);
        CHECK(call.popped(1) == 0);
    }
}

TEST_CASE("recomp: a JBE taken to the table jump bounds it, against a bound held in a register") {
    for (uint32_t x = 0; x < 5; ++x) {
        Call call({x});
        put_rows(call, 0x00020140, {0x00013217, 0x0001321D, 0x00013223});
        gen::f_00013200(call.c);
        const uint32_t expected[] = {21, 22, 23, 0, 0};
        CHECK(call.c.eax == expected[x]);
    }
}

TEST_CASE("recomp: a two-level switch: the bound picks a byte of the byte table, and the byte the row") {
    for (uint32_t x = 0; x < 7; ++x) {
        Call call({x});
        const uint8_t bytes[] = {0, 1, 1, 0, 1};
        for (uint32_t k = 0; k < 5; ++k) call.memory.at<uint8_t>(0x00020160 + k) = bytes[k];
        put_rows(call, 0x00020170, {0x00013317, 0x0001331D});
        gen::f_00013300(call.c);
        const uint32_t expected[] = {31, 32, 32, 31, 32, 0, 0};
        CHECK(call.c.eax == expected[x]);
    }
}

TEST_CASE("recomp: AND bounds a jump table; its row that is not code is never selected (the CRT's memmove)") {
    for (uint32_t x : {1u, 2u, 3u, 5u, 6u, 7u}) {
        Call call({x});
        put_rows(call, 0x00020180, {0x900017CF, 0x0001340E, 0x00013414, 0x0001341A});
        gen::f_00013400(call.c);
        CHECK(call.c.eax == 40u + (x & 3));
    }
}

TEST_CASE("recomp: NEG and SUB's borrow select the rows before a table's address (the CRT's memmove)") {
    for (uint32_t x = 0; x < 5; ++x) {
        Call call({x});
        put_rows(call, 0x000201A0, {0x00013521, 0x0001351B, 0x00013515});   // rows -2, -1 and 0 of 0x000201A8
        gen::f_00013500(call.c);
        const uint32_t expected[] = {51, 52, 53, 0, 0};
        CHECK(call.c.eax == expected[x]);
    }
    for (uint32_t x = 0; x < 4; ++x) {
        Call call({x});
        put_rows(call, 0x000201C0, {0x00013613, 0x00013619});   // rows -2 and -1 of 0x000201C8
        gen::f_00013600(call.c);
        const uint32_t expected[] = {61, 62, 0, 0};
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

TEST_CASE("recomp: FLD of a signalling NaN gives its quiet NaN, in single and double format (game/recomp/ops.h)") {
    // The x87 makes a signalling NaN operand quiet when it loads it (and sets IE, which FNSTSW does not track: spec
    // M13-D6), keeping the payload: FLD m32 / FSTP m32 of 0x7F812345 stores 0x7FC12345, and FLD m64 / FSTP m64 sets the
    // double's quiet bit the same way. Infinities and NaNs that are already quiet load as they are.
    Call call({kData});
    const auto round_trip_32 = [&](uint32_t bits) {
        rc::x87_store_f32(call.c, kData, rc::x87_f32(call.c, bits));
        return call.memory.at<uint32_t>(kData);
    };
    const auto round_trip_64 = [&](uint64_t bits) {
        rc::x87_store_f64(call.c, kData, rc::x87_f64(call.c, bits));
        return call.memory.at<uint64_t>(kData);
    };
    CHECK(round_trip_32(0x7F812345u) == 0x7FC12345u);
    CHECK(round_trip_32(0xFF800001u) == 0xFFC00001u);
    CHECK(round_trip_64(0x7FF0000000012345ull) == 0x7FF8000000012345ull);
    CHECK(round_trip_64(0xFFF0000000000001ull) == 0xFFF8000000000001ull);
    CHECK(round_trip_32(0x7F800000u) == 0x7F800000u);
    CHECK(round_trip_32(0xFFC00001u) == 0xFFC00001u);
    CHECK(round_trip_64(0xFFF0000000000000ull) == 0xFFF0000000000000ull);
    CHECK(round_trip_64(0x7FF8000000000001ull) == 0x7FF8000000000001ull);
}

namespace {
uint64_t bits_of_double(double d) {
    uint64_t b;
    std::memcpy(&b, &d, 8);
    return b;
}
}  // namespace

TEST_CASE("recomp: FLD m64 sets DE on a denormal, FST m32 and FSTP m64 set UE on a tiny inexact value (x87_narrow)") {
    // FLD p[0] (a double), FST it as a float at p+8, FSTP it as a double at p+0x10, FNSTSW AX with the stack empty:
    // TOP is 0, PE (0x20) is always reported, UE is 0x10 and DE 0x02 (game/recomp/ops.h). The x87 detects tininess
    // after rounding (the value rounded to 24 bits with an unbounded exponent is below 2^-126), and with underflow
    // masked reports it only when the stored value differs (Intel SDM vol. 1, 4.9.1.5). The status words are the
    // x87's own: tests/game_hybrid/test_x87_store_hardware.cpp runs the same instructions on the PC's x87. The FSTP m64
    // adds nothing here: a value it could underflow is a double denormal, which FST m32 has already flagged.
    struct Case {
        uint64_t input;
        uint32_t single;     // the float FST m32 stores
        uint16_t status;     // AX
        const char* what;
    };
    const Case cases[] = {
        {bits_of_double(1.5), 0x3FC00000u, 0x0020, "a normal value"},
        {0x8000000000000000ull, 0x80000000u, 0x0020, "-0: zero is never tiny"},
        {bits_of_double(std::ldexp(1.0, -126)), 0x00800000u, 0x0020, "FLT_MIN: not below the smallest normal float"},
        {bits_of_double(std::ldexp(1.0, -130)), 0x00080000u, 0x0020, "a float denormal that fits: tiny but exact"},
        {bits_of_double(std::ldexp(1.0, -130) + std::ldexp(1.0, -160)), 0x00080000u, 0x0030,
         "tiny and inexact as a float"},
        {bits_of_double(std::ldexp(1.0, -126) - std::ldexp(1.0, -151)), 0x00800000u, 0x0020,
         "2^-126 - 2^-151: 24 bits round it to FLT_MIN (a tie, to even), so it is not tiny after rounding: no UE"},
        {0x380FFFFFEFFFFFFFull, 0x00800000u, 0x0030,
         "just below 2^-126 - 2^-151: stored as FLT_MIN, but 24 bits round it to 2^-126 - 2^-150, which is tiny"},
        {bits_of_double(std::ldexp(1.0, -126) - std::ldexp(1.0, -150)), 0x00800000u, 0x0030,
         "2^-126 - 2^-150: 24 bits hold it (tiny), and as a denormal it ties to FLT_MIN"},
        {bits_of_double(std::ldexp(1.0, -126) - std::ldexp(1.0, -149)), 0x007FFFFFu, 0x0020,
         "the largest float denormal: tiny but exact"},
        {bits_of_double(-std::ldexp(1.0, -150)), 0x80000000u, 0x0030, "half the smallest float denormal: ties to -0"},
        {0x0000000000000001ull, 0x00000000u, 0x0032, "the smallest double denormal: DE, then UE"},
        {0x800FFFFFFFFFFFFFull, 0x80000000u, 0x0032, "the largest negative double denormal"},
        {0x0010000000000000ull, 0x00000000u, 0x0030, "DBL_MIN: a normal double, tiny as a float"},
        {0x7FF0000000000000ull, 0x7F800000u, 0x0020, "infinity"},
        {0x7FF0000000012345ull, 0x7FC00000u, 0x0020, "a signalling NaN, quiet once loaded (IE is not tracked)"},
        {bits_of_double(1e300), 0x7F800000u, 0x0020, "too large for a float: infinity (OE is not tracked)"},
    };
    for (const Case& test : cases) {
        CAPTURE(test.what);
        Call call({kData});
        call.memory.at<uint64_t>(kData) = test.input;
        gen::f_00013B00(call.c);
        CHECK(call.memory.at<uint32_t>(kData + 8) == test.single);
        const uint64_t quiet = test.input == 0x7FF0000000012345ull ? 0x7FF8000000012345ull : test.input;
        CHECK(call.memory.at<uint64_t>(kData + 0x10) == quiet);
        CHECK((call.c.eax & 0xFFFFu) == test.status);
        CHECK(call.c.x87_status == (test.status & 0x12u));   // only the sticky flags it raised; PE is reported, not kept
    }
}

TEST_CASE("recomp: FSTP m64 sets UE for every denormal double, the rule's documented approximation (x87_fst_f64)") {
    // Not the x87's behaviour, a known deviation (spec M13-D5, AGENTS.md "Recompiling game code"). The x87 sets UE on
    // FSTP m64 only when the store rounds: its register's 15-bit exponent holds a denormal double's value exactly, so
    // FLD m64 of a denormal stored back, or an exact product, sets none (tests/game_hybrid/test_x87_store_hardware.cpp
    // shows it on the PC's x87), while an inexact result rounded into the denormal range sets it. The translation's
    // value is a double already: it cannot show whether the x87's value was exact, and the rule sets UE for every
    // denormal double and for nothing else, not for zero, the smallest normal, an infinity or a NaN
    // (game/recomp/ops.h). The NaNs are quiet: FLD quiets a signalling one, so no store sees one (and a 32-bit x86
    // build returns a double in ST0, whose load would quiet it here too).
    const std::pair<uint64_t, bool> cases[] = {
        {0x0000000000000001ull, true},  {0x000FFFFFFFFFFFFFull, true},  {0x8000000000000001ull, true},
        {0x0008000000000000ull, true},  {0x0000000000000000ull, false}, {0x8000000000000000ull, false},
        {0x0010000000000000ull, false}, {0x3FF0000000000000ull, false}, {0x7FF0000000000000ull, false},
        {0x7FF8000000000001ull, false}, {0xFFF8000000000001ull, false},
    };
    for (const auto& [input, underflow] : cases) {
        CAPTURE(input);
        rc::Cpu c;
        const double out = rc::x87_fst_f64(c, rc::as_f64(input));
        CHECK(bits_of_double(out) == input);
        CHECK(c.x87_status == (underflow ? rc::kX87Underflow : 0u));
    }
}

namespace {
// The x87 helpers' rules written as one function each (game/recomp/ops.h splits each into an inlined test and an
// outlined rest, spec M18 T5.2): the reference the split must equal, on every operand. The float store's UE is the
// x87's: tiny after rounding to 24 bits with an unbounded exponent, which to nearest is a magnitude below
// 2^-126 - 2^-151 (0x380FFFFFF0000000), and inexact.
double reference_f32(uint16_t& status, uint32_t bits) {
    if ((bits & 0x7F800000u) == 0 && (bits & 0x007FFFFFu) != 0) status |= rc::kX87Denormal;
    if ((bits & 0x7FFFFFFFu) > 0x7F800000u) bits |= 0x00400000u;
    return double(rc::as_f32(bits));
}
double reference_f64(uint16_t& status, uint64_t bits) {
    if ((bits & 0x7FF0000000000000ull) == 0 && (bits & 0x000FFFFFFFFFFFFFull) != 0) status |= rc::kX87Denormal;
    if ((bits & 0x7FFFFFFFFFFFFFFFull) > 0x7FF0000000000000ull) bits |= 0x0008000000000000ull;
    return rc::as_f64(bits);
}
float reference_fst_f32(uint16_t& status, double v) {
    const float f = float(v);
    if (v != 0.0 && std::fabs(v) < std::ldexp(1.0, -126) - std::ldexp(1.0, -151) && double(f) != v)
        status |= rc::kX87Underflow;
    return f;
}
void reference_fst_f64(uint16_t& status, double v) {
    if (std::fpclassify(v) == FP_SUBNORMAL) status |= rc::kX87Underflow;
}

// Operands at every exponent edge the helpers test (0, 1, the float range's ends inside a double, the largest, the
// infinity and NaN field), with the fractions at their edges and both signs, then a spread of other patterns.
std::vector<uint64_t> double_operands() {
    std::vector<uint64_t> out;
    const uint32_t exponents[] = {0x000, 0x001, 0x002, 0x368, 0x369, 0x36A, 0x36B, 0x37F, 0x380, 0x381,
                                  0x382, 0x3FE, 0x3FF, 0x400, 0x47E, 0x47F, 0x480, 0x7FD, 0x7FE, 0x7FF};
    const uint64_t fractions[] = {0, 1, 2, 0x0000000010000000ull, 0x000000001FFFFFFFull, 0x0000000020000000ull,
                                  0x0007FFFFFFFFFFFFull, 0x0008000000000000ull, 0x0008000000000001ull,
                                  0x000FFFFFE0000000ull, 0x000FFFFFF0000000ull, 0x000FFFFFFFFFFFFEull,
                                  0x000FFFFFFFFFFFFFull, 0x00023456789ABCDEull};
    for (uint64_t sign : {0ull, 1ull})
        for (uint32_t exponent : exponents)
            for (uint64_t fraction : fractions) out.push_back((sign << 63) | (uint64_t(exponent) << 52) | fraction);
    uint64_t x = 0x9E3779B97F4A7C15ull;   // splitmix64's increment, as a seed
    for (int i = 0; i < 200000; ++i) {
        x = x * 6364136223846793005ull + 1442695040888963407ull;
        out.push_back(x);
        // And as many below FLT_MIN, where the float store's rule is decided.
        out.push_back((x & 0x800FFFFFFFFFFFFFull) | (uint64_t(0x340 + (x >> 58)) << 52));
    }
    return out;
}
}  // namespace

TEST_CASE("recomp: the x87 loads and stores keep DE, UE and NaN quieting exactly on every operand (game/recomp/ops.h)") {
    // Every float bit pattern with an exponent at an edge, and a stride through the rest.
    std::vector<uint32_t> singles;
    for (uint32_t sign : {0u, 1u})
        for (uint32_t exponent : {0x00u, 0x01u, 0x02u, 0x7Eu, 0x7Fu, 0x80u, 0xFDu, 0xFEu, 0xFFu})
            for (uint32_t fraction : {0x000000u, 0x000001u, 0x000002u, 0x3FFFFFu, 0x400000u, 0x400001u, 0x7FFFFEu,
                                      0x7FFFFFu, 0x123456u})
                singles.push_back((sign << 31) | (exponent << 23) | fraction);
    for (uint64_t bits = 0; bits <= 0xFFFFFFFFull; bits += 65521) singles.push_back(uint32_t(bits));
    size_t mismatches = 0;
    for (uint32_t bits : singles) {
        rc::Cpu c;
        uint16_t status = 0;
        const double got = rc::x87_f32(c, bits);
        const double want = reference_f32(status, bits);
        if (bits_of_double(got) != bits_of_double(want) || c.x87_status != status) ++mismatches;
    }
    CHECK(mismatches == 0);
    for (uint64_t bits : double_operands()) {
        rc::Cpu c;
        uint16_t status = 0;
        const double got = rc::x87_f64(c, bits);
        const double want = reference_f64(status, bits);
        if (bits_of_double(got) != bits_of_double(want) || c.x87_status != status) ++mismatches;
        // The stores take the value as the x87 stack holds it: a signalling NaN never reaches one (FLD quiets it).
        const double value = want;
        rc::Cpu store;
        uint16_t store_status = 0;
        const float single = rc::x87_fst_f32(store, value);
        const float single_want = reference_fst_f32(store_status, value);
        if (rc::bits_of(single) != rc::bits_of(single_want) || store.x87_status != store_status) ++mismatches;
        rc::Cpu wide;
        uint16_t wide_status = 0;
        const double stored = rc::x87_fst_f64(wide, value);
        reference_fst_f64(wide_status, value);
        if (bits_of_double(stored) != bits_of_double(value) || wide.x87_status != wide_status) ++mismatches;
    }
    CHECK(mismatches == 0);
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

TEST_CASE("recomp: a jump with a value on the dynamic x87 stack leaves it there for its target") {
    Call call({as_bits(1.25f)});
    gen::f_00012400(call.c);
    CHECK(call.c.returns_float == 1u);
    CHECK(call.c.st0 == 2.5);
    CHECK(call.c.st_top == 0u);
}

TEST_CASE("recomp: FSUBR ST0,ST1 and FDIVP ST1,ST0 take their operands the x87's way round") {
    // 6, 2: FSUBR ST0 = ST1 - ST0 = 4; FDIVP ST1 = ST1 / ST0 = 6 / 4, popped.
    Call call({kData});
    call.memory.at<float>(kData) = 6.0f;
    call.memory.at<float>(kData + 4) = 2.0f;
    gen::f_00012500(call.c);
    CHECK(call.memory.at<float>(kData + 8) == 1.5f);
}

TEST_CASE("recomp: FCOMI's CF and FXCH pick the larger of two values") {
    for (const auto& [a, b, larger] : {std::array<float, 3>{3.0f, 7.0f, 7.0f}, std::array<float, 3>{9.0f, 7.0f, 9.0f}}) {
        Call call({kData});
        call.memory.at<float>(kData) = a;
        call.memory.at<float>(kData + 4) = b;
        gen::f_00012580(call.c);
        CHECK(call.memory.at<float>(kData + 8) == larger);
    }
}

TEST_CASE("recomp: FILD and FISTP of 64-bit integers") {
    Call call({kData});
    call.memory.at<int64_t>(kData) = (int64_t(1) << 40) + 3;
    gen::f_00012600(call.c);
    CHECK(call.memory.at<int64_t>(kData + 8) == (int64_t(1) << 41) + 6);
}

TEST_CASE("recomp: FILD of a 64-bit integer converts exactly, whether or not it fits 32 bits") {
    // x87_fild_i64 takes the cheap signed 32-bit conversion when the value fits and the 64-bit one (the Vita's soft
    // __aeabi_l2d) otherwise; every value must give the 64-bit conversion's own result, bit for bit.
    const int64_t values[] = {0, 1, -1, 42, -42, INT32_MAX, INT32_MIN, int64_t(INT32_MAX) + 1, int64_t(INT32_MIN) - 1,
                              (int64_t(1) << 53) - 1, (int64_t(1) << 53) + 1, (int64_t(1) << 62) + 12345, INT64_MAX, INT64_MIN};
    for (const int64_t value : values) {
        const double expected = double(value);
        const double got = rc::x87_fild_i64(value);
        CHECK(std::memcmp(&expected, &got, sizeof expected) == 0);
    }
    // Through the translation: a small negative value takes the 32-bit path inside the generated code.
    Call small({kData});
    small.memory.at<int64_t>(kData) = -1234567;
    gen::f_00012600(small.c);
    CHECK(small.memory.at<int64_t>(kData + 8) == -2469134);
}

TEST_CASE("recomp: FISTP rounds by the control word FLDCW loaded") {
    Call chop({kData});
    chop.memory.at<uint16_t>(kData + 0x10) = 0x0E7F;   // round toward zero
    chop.memory.at<float>(kData + 0x14) = -2.7f;
    gen::f_00012680(chop.c);
    CHECK(chop.memory.at<int32_t>(kData + 0x18) == -2);
    CHECK(chop.c.x87_control == 0x0E7Fu);
    Call nearest({kData});
    nearest.memory.at<uint16_t>(kData + 0x10) = 0x027F;   // the game's own: to nearest
    nearest.memory.at<float>(kData + 0x14) = -2.5f;
    gen::f_00012680(nearest.c);
    CHECK(nearest.memory.at<int32_t>(kData + 0x18) == -2);   // a tie goes to the even neighbour
}

TEST_CASE("recomp: ADD and ADC carry across a 64-bit sum, SUB and SBB borrow across a difference, NEG") {
    Call add({kData});
    add.memory.at<uint64_t>(kData) = 0x00000001FFFFFFFFull;
    add.memory.at<uint64_t>(kData + 8) = 2;
    gen::f_00012700(add.c);
    CHECK(add.memory.at<uint64_t>(kData + 0x10) == 0x0000000200000001ull);
    CHECK(add.c.eax == 0xFFFFFFFFu);   // -(1)
    Call sub({kData});
    sub.memory.at<uint64_t>(kData) = 0x0000000200000000ull;
    sub.memory.at<uint64_t>(kData + 8) = 1;
    gen::f_00012740(sub.c);
    CHECK(sub.memory.at<uint64_t>(kData + 0x10) == 0x00000001FFFFFFFFull);
}

TEST_CASE("recomp: BT takes the bit number modulo 32 for a register operand") {
    const uint32_t cases[][2] = {{1, 1}, {2, 0}, {33, 1}};
    for (const auto& c : cases) {
        Call call({0b1010u, c[0]});
        gen::f_00012780(call.c);
        CHECK(call.c.eax == c[1]);
    }
}

TEST_CASE("recomp: LOCK CMPXCHG stores only when the value is the expected one") {
    Call equal({kData, 5, 9});
    equal.memory.at<uint32_t>(kData) = 5;
    gen::f_00012800(equal.c);
    CHECK(equal.memory.at<uint32_t>(kData) == 9u);
    CHECK(equal.c.eax == 1u);
    Call other({kData, 4, 9});
    other.memory.at<uint32_t>(kData) = 5;
    gen::f_00012800(other.c);
    CHECK(other.memory.at<uint32_t>(kData) == 5u);
    CHECK(other.c.eax == 0u);
}

TEST_CASE("recomp: REP STOSD fills, and REP MOVSB with DF set copies backwards over an overlap") {
    Call fill({kData, 0xABCDu, 3});
    fill.memory.at<uint32_t>(kData + 12) = 0x5555;
    gen::f_00012880(fill.c);
    for (uint32_t i = 0; i < 3; ++i) CHECK(fill.memory.at<uint32_t>(kData + 4 * i) == 0xABCDu);
    CHECK(fill.memory.at<uint32_t>(kData + 12) == 0x5555u);
    // Bytes 1 2 3 4 at kData, copied two bytes up from their last bytes down: the overlap needs the backward order.
    Call copy({kData + 3, kData + 5, 4});
    for (uint32_t i = 0; i < 4; ++i) copy.memory.at<uint8_t>(kData + i) = uint8_t(i + 1);
    gen::f_00012900(copy.c);
    for (uint32_t i = 0; i < 4; ++i) CHECK(copy.memory.at<uint8_t>(kData + 2 + i) == i + 1);
    CHECK(copy.c.direction == 0u);   // the CLD after it
}

TEST_CASE("recomp: REPE CMPSB stops at the first difference") {
    Call same({kData, kData + 0x10, 4});
    for (uint32_t i = 0; i < 4; ++i) same.memory.at<uint8_t>(kData + i) = same.memory.at<uint8_t>(kData + 0x10 + i) = 7;
    gen::f_00012980(same.c);
    CHECK(same.c.eax == 0u);
    Call differ({kData, kData + 0x10, 4});
    for (uint32_t i = 0; i < 4; ++i) differ.memory.at<uint8_t>(kData + i) = differ.memory.at<uint8_t>(kData + 0x10 + i) = 7;
    differ.memory.at<uint8_t>(kData + 0x12) = 8;
    gen::f_00012980(differ.c);
    CHECK(differ.c.eax == 1u);
    Call none({kData, kData + 0x10, 0});   // nothing compared: ZF from XOR EAX, EAX
    gen::f_00012980(none.c);
    CHECK(none.c.eax == 0u);
}

TEST_CASE("recomp: PUSHFD pushes CF, PF, ZF, SF and OF at their EFLAGS bits") {
    const uint32_t cases[][2] = {{5, 0x044}, {3, 0x081}, {0x80000004u, 0x804}};
    for (const auto& c : cases) {
        Call call({c[0]});
        gen::f_00012A00(call.c);
        CHECK(call.c.eax == c[1]);
    }
}

TEST_CASE("recomp: ADDPS, MULPS, SHUFPS and MINPS lane by lane") {
    Call call({kData});
    const float a[4] = {1, 2, 3, 4};
    const float b[4] = {100, 1000, 1000, 0.5f};
    for (int i = 0; i < 4; ++i) {
        call.memory.at<float>(kData + 4 * i) = a[i];
        call.memory.at<float>(kData + 0x10 + 4 * i) = b[i];
    }
    gen::f_00012A80(call.c);
    // (a + b)^2 = 10201, 1004004, 1006009, 20.25, reversed by SHUFPS 0x1B, then the smaller of it and b.
    const float expected[4] = {20.25f, 1000.0f, 1000.0f, 0.5f};
    for (int i = 0; i < 4; ++i) CHECK(call.memory.at<float>(kData + 0x20 + 4 * i) == expected[i]);
}

TEST_CASE("recomp: CMPLTPS gives all-ones masks, false for a NaN; CVTTSS2SI truncates") {
    Call call({kData});
    const uint32_t nan_bits = 0x7FC00000u;
    const float a[4] = {1, 5, 0, -2};
    const float b[4] = {2, 5, 1, -3};
    for (int i = 0; i < 4; ++i) {
        call.memory.at<float>(kData + 4 * i) = a[i];
        call.memory.at<float>(kData + 0x10 + 4 * i) = b[i];
    }
    call.memory.at<uint32_t>(kData + 8) = nan_bits;
    call.memory.at<float>(kData + 0x30) = -7.9f;
    gen::f_00012B00(call.c);
    const uint32_t expected[4] = {0xFFFFFFFFu, 0, 0, 0};
    for (int i = 0; i < 4; ++i) CHECK(call.memory.at<uint32_t>(kData + 0x20 + 4 * i) == expected[i]);
    CHECK(call.c.eax == uint32_t(-7));
}

TEST_CASE("recomp: STMXCSR reports the precision flag set, as the original's first inexact SSE result leaves it") {
    // The translation does not collect its own SSE flags; PE is the one every run sets, and nothing clears it (the game
    // runs no LDMXCSR), so it is reported set, as FNSTSW reports the x87's PE (game/recomp/ops.h).
    // 0x1F80 is the reset value (every exception masked, no flag set); 0x1F82 has DE, which is kept.
    const std::pair<uint32_t, uint32_t> cases[] = {{0x1F80u, 0x1FA0u}, {0x1F82u, 0x1FA2u}};
    for (const auto& [mxcsr, stored] : cases) {
        Call call({kData});
        call.c.mxcsr = mxcsr;
        gen::f_00012B80(call.c);
        CHECK(call.memory.at<uint32_t>(kData) == stored);
        CHECK(call.c.mxcsr == mxcsr);   // the register itself is unchanged
    }
}

TEST_CASE("recomp: a call-free spin on a guest flag that is already set runs its body once") {
    Call call({kData});
    call.memory.at<uint32_t>(kData) = 1;
    gen::f_00012C00(call.c);
    CHECK(call.c.eax == 1u);
    CHECK(call.popped(1) == 0);   // cdecl: RET popped only the return address
}

TEST_CASE("recomp: a call-free spin rereads the guest flag another thread sets (the loop barrier)") {
    // spin_on_flag counts until the dword at its argument is not 0, as CRI's idle-counter thread 0x0013B180 does. The
    // loop holds no call, so only JSRF_RC_LOOP_BARRIER on its back edge makes the compiler read the flag again: without
    // it GCC kept the flag in a register over DirectMemory and the loop never ended (spec M16-D9). This file also
    // builds as jsrf_recomp_direct_tests, over the DirectMemory translation. Guest memory is plain bytes the guest's
    // threads share, as on the Xbox, so the flag is written with a plain store.
    Call call({kData});
    std::atomic<bool> started{false}, finished{false};
    std::thread spinner([&] {
        started = true;
        gen::f_00012C00(call.c);
        finished = true;
    });
    while (!started) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));   // let it go round the loop
    call.memory.at<uint32_t>(kData) = 1;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!finished && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (!finished) {
        // The spinner cannot be stopped or joined, and it reads `call`, so the process ends here rather than hang.
        std::fprintf(stderr, "recomp: spin_on_flag (0x00012C00) never saw the flag set; is the loop barrier gone?\n");
        std::fflush(stderr);
        std::_Exit(EXIT_FAILURE);
    }
    spinner.join();
    CHECK(call.c.eax >= 1u);
    CHECK(call.popped(1) == 0);
}

TEST_CASE("recomp: the dispatch table finds every entry point for indirect calls") {
    gen::register_translation();
    CHECK(rc::find_function(0x00011000) == &gen::f_00011000);
    CHECK(rc::find_function(0x00011E80) == &gen::f_00011E80);
    CHECK(rc::find_function(0x00011001) == nullptr);
    CHECK(rc::find_function(0x00013180) == &gen::f_00013180);   // a jump table's row outside its function
    // Flags: a function start, reached only by CALL; flags_entry is jumped into by less_than_5; outside_case starts
    // no known function and is reached by a jump; 0x00013701 lies inside overlapped's MOV at 0x00013700, so it is
    // demoted, and the six bytes of code decoded from 0x00013700 cover it.
    size_t count = 0;
    const rc::DispatchEntry* entries = rc::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].address == 0x00011000) {
            CHECK(entries[i].flags == (rc::kEntryFunctionStart | rc::kEntryCallOnly));
            CHECK(entries[i].code_bytes == 9u);
        }
        if (entries[i].address == 0x00011E80) CHECK(entries[i].flags == rc::kEntryFunctionStart);
        if (entries[i].address == 0x00013180) CHECK(entries[i].flags == 0u);
        if (entries[i].address == 0x00013700) {
            CHECK(entries[i].flags == (rc::kEntryFunctionStart | rc::kEntryCallOnly));
            CHECK(entries[i].code_bytes == 6u);
        }
        if (entries[i].address == 0x00013701) CHECK(entries[i].flags == 0u);
    }
}

TEST_CASE("recomp: a constructor stores its vtable, whose rows reach their functions through the dispatch table") {
    // ctor (thiscall) stores the vtable 0x00020200 at [ecx]; a virtual call reads a row and calls what is there, which
    // the coverage guard (tools/recomp/coverage.py) requires to be a translated entry.
    gen::register_translation();
    Call call({});
    call.c.ecx = kData;
    gen::f_00013800(call.c);
    CHECK(call.c.eax == kData);
    CHECK(call.memory.dword(kData) == 0x00020200u);
    put_rows(call, 0x00020200, {0x00013840, 0x00013850});
    for (uint32_t k = 0; k < 2; ++k) {
        const rc::Function method = rc::find_function(call.memory.dword(0x00020200 + 4 * k));
        REQUIRE(method != nullptr);
        Call virtual_call({});
        method(virtual_call.c);
        CHECK(virtual_call.c.eax == k + 1);   // method_a returns 1, method_b 2
    }
}

// Calls through data (fixtures.py "calls through data"): each target is reached through the dispatch table, which the
// coverage guard requires to hold it.
TEST_CASE("recomp: a call table calls the row its bound check allows, through the dispatch table") {
    gen::register_translation();
    for (uint32_t x = 0; x < 4; ++x) {
        Call call({x});
        put_rows(call, 0x00020240, {0x00013840, 0x00013850});
        gen::f_00013900(call.c);
        const uint32_t expected[] = {1, 2, 0, 0};   // method_a, method_b, then past cmp eax, 1 ; ja
        CHECK(call.c.eax == expected[x]);
        CHECK(call.popped(1) == 0);   // cdecl: the caller pops its argument
    }
}

TEST_CASE("recomp: a row loaded into a register and called runs the state's function") {
    gen::register_translation();
    for (uint32_t state = 0; state < 2; ++state) {
        Call call({});
        put_rows(call, 0x00020250, {0x00013850, 0x00013840});
        call.memory.at<uint32_t>(kData + 0x10) = state;
        call.c.ecx = kData;
        gen::f_00013920(call.c);
        CHECK(call.c.eax == 2u - state);   // state 0: method_b's 2, state 1: method_a's 1
        CHECK(call.popped(0) == 0);
    }
}

TEST_CASE("recomp: a call through a function pointer runs what the code stored there") {
    gen::register_translation();
    Call call({});
    put_rows(call, 0x00020300, {0x00013840});
    gen::f_00013940(call.c);
    CHECK(call.memory.dword(0x00020300) == 0x00013850u);
    CHECK(call.c.eax == 2u);   // method_b, stored over method_a
}

// Indirect calls through the indirect-call table (game/recomp/runtime.h, spec M18-D7, Task T5.3).
namespace {
// Records the targets an indirect call found no entry for (Hooks::call_external), for one test: each returns as a
// cdecl function would, popping its return address, with 0xEEEEEEEE in EAX.
struct ExternalCalls {
    static inline std::vector<uint32_t> targets;
    const rc::Hooks* saved = rc::current_hooks();   // put back when the test ends, however it ends
    rc::Hooks hooks{};
    ExternalCalls() {
        targets.clear();
        hooks.call_external = [](rc::Cpu& c, uint32_t target) {
            targets.push_back(target);
            c.eax = 0xEEEEEEEEu;
            c.esp += 4;
        };
        rc::set_hooks(&hooks);
    }
    ~ExternalCalls() { rc::set_hooks(saved); }
};

// Installs an override for one test and removes it when the test ends, also when a failed REQUIRE ends it early, so a
// later test that reaches the entry runs its translation.
struct ScopedOverride {
    uint32_t address;
    bool installed;
    ScopedOverride(uint32_t at, rc::Function override) : address(at), installed(rc::set_override(at, override)) {}
    ~ScopedOverride() {
        if (installed) rc::set_override(address, nullptr);
    }
    ScopedOverride(const ScopedOverride&) = delete;
    ScopedOverride& operator=(const ScopedOverride&) = delete;
};

// Stands in for method_a (int(): 1) as an override: 7, popping the return address.
void returns_seven(rc::Cpu& c) {
    c.eax = 7;
    c.esp += 4;
}

// call_register's call of the row of `state` in its table {method_b, method_a}: EAX after it.
uint32_t call_state(uint32_t state) {
    Call call({});
    put_rows(call, 0x00020250, {0x00013850, 0x00013840});
    call.memory.at<uint32_t>(kData + 0x10) = state;
    call.c.ecx = kData;
    gen::f_00013920(call.c);
    return call.c.eax;
}
}  // namespace

TEST_CASE("recomp: an indirect call reads its operand before it pushes the return address over it") {
    // call_below_stack stores method_a's address in the dword below ESP and calls through it: CALL reads method_a
    // there, then pushes its return address (0x00013C0C) into that dword.
    gen::register_translation();
    ExternalCalls external;
    Call call({});
    gen::f_00013C00(call.c);
    CHECK(external.targets.empty());
    CHECK(call.c.eax == 1u);   // method_a
    CHECK(call.memory.dword(kStackTop - 8) == 0x00013C0Cu);
    CHECK(call.popped(0) == 0);
}

TEST_CASE("recomp: an indirect call runs what its target's slot holds when it runs, at every site") {
    // The indirect-call table keeps where each entry's Function is, not the Function: an override installed after the
    // table was built runs at each site that calls it, and the translation again once it is removed (spec M14-D11).
    gen::register_translation();
    CHECK(call_state(1) == 1u);   // method_a's translation
    std::optional<ScopedOverride> seven(std::in_place, 0x00013840, &returns_seven);
    REQUIRE(seven->installed);
    CHECK(call_state(1) == 7u);
    CHECK(call_state(0) == 2u);   // the site's other target, method_b, keeps its translation
    CHECK(call_state(1) == 7u);
    {
        Call call({0});   // call_table's row 0, method_a, through another site
        put_rows(call, 0x00020240, {0x00013840, 0x00013850});
        gen::f_00013900(call.c);
        CHECK(call.c.eax == 7u);
    }
    seven.reset();   // the translation again
    CHECK(call_state(1) == 1u);
}

TEST_CASE("recomp: an indirect call of an address with no entry leaves through call_external") {
    gen::register_translation();
    ExternalCalls external;
    for (uint32_t state = 0; state < 2; ++state) {
        Call call({});
        put_rows(call, 0x00020250, {0x00013841, 0x00000000});   // inside method_a, and address 0
        call.memory.at<uint32_t>(kData + 0x10) = state;
        call.c.ecx = kData;
        gen::f_00013920(call.c);
        CHECK(call.c.eax == 0xEEEEEEEEu);
        CHECK(call.popped(0) == 0);
    }
    CHECK(external.targets == std::vector<uint32_t>{0x00013841u, 0x00000000u});
}

TEST_CASE("recomp: a routine handed to a registrar is a translated entry the registrar's caller can call") {
    gen::register_translation();
    Call call({});
    gen::f_00013970(call.c);
    CHECK(call.c.eax == 0x00013840u);   // _atexit returns the routine it was given
    CHECK(call.popped(0) == 0);
    const rc::Function routine = rc::find_function(call.c.eax);
    REQUIRE(routine != nullptr);
    Call later({});
    routine(later.c);
    CHECK(later.c.eax == 1u);   // method_a
}

TEST_CASE("recomp: a start inside another function's instruction keeps the translation of the bytes there") {
    Call outer({});
    gen::f_00013700(outer.c);   // mov eax, 0xc3; ret
    CHECK(outer.c.eax == 0xC3u);
    Call inner({});
    inner.c.eax = 7;
    gen::f_00013701(inner.c);   // the C3 inside the MOV: ret
    CHECK(inner.c.eax == 7u);
    CHECK(inner.popped(0) == 0);
}

namespace {

// Spec M26-D6: what the shadow-store hook heard, while a test installs it.
std::vector<std::pair<uint32_t, uint32_t>> g_shadow_stores;
void note_shadow_store(uint32_t address, uint32_t size) {
    g_shadow_stores.emplace_back(address, size);
}

// A call whose guest memory reaches past the D3D shadow region (0x0019DCE0-0x0019E340).
struct ShadowCall {
    test_support::GuestMemory memory{kLow, 0x001A0000};
    rc::Cpu c;
    explicit ShadowCall(std::initializer_list<uint32_t> args) {
        c.esp = kStackTop;
        const uint32_t* first = args.begin();
        for (size_t i = args.size(); i > 0; --i) push(first[i - 1]);
        push(kReturn);
    }
    void push(uint32_t v) {
        c.esp -= 4;
        memory.at<uint32_t>(c.esp) = v;
    }
};

}  // namespace

TEST_CASE("recomp: a function that names the shadow region reports each store into it, however its address is formed") {
    // shadow_stores: [0x0019DED8] = v by its address, [ESI + 4] = v with ESI = 0x0019DF20, the low byte at the region's
    // last byte 0x0019E33F, then v at 0x00030000, outside the region.
    ShadowCall call({0x11223344u});
    g_shadow_stores.clear();
    rc::g_shadow_store_hook = &note_shadow_store;
    gen::f_00013D00(call.c);
    rc::g_shadow_store_hook = nullptr;
    CHECK(g_shadow_stores == std::vector<std::pair<uint32_t, uint32_t>>{{0x0019DED8u, 4u}, {0x0019DF24u, 4u},
                                                                         {0x0019E33Fu, 1u}});
    CHECK(call.memory.at<uint32_t>(0x0019DED8) == 0x11223344u);
    CHECK(call.memory.at<uint32_t>(0x0019DF24) == 0x11223344u);
    CHECK(call.memory.at<uint8_t>(0x0019E33F) == 0x44u);
    CHECK(call.memory.at<uint32_t>(0x00030000) == 0x11223344u);

    // With no hook the stores are only stores.
    ShadowCall quiet({0x55667788u});
    g_shadow_stores.clear();
    gen::f_00013D00(quiet.c);
    CHECK(g_shadow_stores.empty());
    CHECK(quiet.memory.at<uint32_t>(0x0019DED8) == 0x55667788u);
}

TEST_CASE("recomp: a string store across the shadow region's end reports the part inside it") {
    // shadow_fill: REP STOSD of eight zero dwords from 0x0019E330: 16 bytes inside the region, 16 past its end.
    ShadowCall call({});
    for (uint32_t a = 0x0019E330; a < 0x0019E350; a += 4) call.memory.at<uint32_t>(a) = 0xFFFFFFFFu;
    g_shadow_stores.clear();
    rc::g_shadow_store_hook = &note_shadow_store;
    gen::f_00013D40(call.c);
    rc::g_shadow_store_hook = nullptr;
    CHECK(g_shadow_stores == std::vector<std::pair<uint32_t, uint32_t>>{{0x0019E330u, 16u}});
    for (uint32_t a = 0x0019E330; a < 0x0019E350; a += 4) CHECK(call.memory.at<uint32_t>(a) == 0u);
    CHECK(call.c.ecx == 0u);
    CHECK(call.c.edi == 0x0019E350u);
}
