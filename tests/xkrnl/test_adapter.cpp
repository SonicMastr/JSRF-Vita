// Adapters (spec M14-D7): a host function called the way translated x86 code calls it, with its arguments on a guest
// stack and in ECX/EDX. Each case builds the stack a caller would (the return address at ESP, then the arguments,
// low dword first) and checks what the function received, the result registers and ESP afterwards.
#include <doctest/doctest.h>
#include <xkrnl/adapter.h>
#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>
#include <xkrnl/xbox_types.h>

#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "guest_block.h"

using namespace xkrnl;

namespace {

constexpr uint32_t kReturnAddress = 0x00123456;

// A guest stack in the block: ESP points at the return address, the arguments follow.
GuestFrame frame_with_stack(test_support::GuestBlock& block, std::initializer_list<uint32_t> arguments) {
    auto* stack = static_cast<uint32_t*>(block.bytes(0x100));
    uint32_t* top = stack + 0x20;   // room below for nothing; the adapter only reads upward
    top[0] = kReturnAddress;
    size_t i = 1;
    for (uint32_t a : arguments) top[i++] = a;
    GuestFrame f;
    f.esp = test_support::GuestBlock::addr(top);
    return f;
}

// What the functions below received.
struct Received {
    uint32_t a = 0, b = 0, c = 0;
    uint64_t wide = 0;
    float single = 0;
    double dbl = 0;
    LARGE_INTEGER large{};
    uint8_t byte = 0;
    uint32_t pointed = 0;
} g_got;

uint32_t XBOXAPI three_dwords(uint32_t a, uint32_t b, uint32_t c) {
    g_got.a = a;
    g_got.b = b;
    g_got.c = c;
    return a + b + c;
}

// KeSetTimer's shape: a pointer, an 8-byte structure by value (two stack dwords), a pointer.
BOOLEAN XBOXAPI pointer_large_pointer(xmem::GuestPtr<uint32_t> p, LARGE_INTEGER due, xmem::GuestPtr<uint32_t> q) {
    g_got.pointed = *p;
    g_got.large = due;
    g_got.c = q.address();
    return 0x01;
}

uint64_t XBOXAPI wide_result(uint64_t value, float scale) {
    g_got.wide = value;
    g_got.single = scale;
    return value * 2;
}

float XBOXAPI float_result(double d) {
    g_got.dbl = d;
    return float(d) * 0.5f;
}

void XBOXAPI no_result(uint8_t byte) {
    g_got.byte = byte;
}

int8_t XBOXAPI negative_byte() {
    return -2;
}

// KfRaiseIrql's shape: a byte in CL, a byte result in AL.
KIRQL XFASTCALL fastcall_byte(KIRQL new_irql) {
    g_got.byte = new_irql;
    return 2;
}

// Two register arguments and one on the stack.
uint32_t XFASTCALL fastcall_three(uint32_t a, uint32_t b, uint32_t c) {
    g_got.a = a;
    g_got.b = b;
    g_got.c = c;
    return a ^ b ^ c;
}

// MSVC's fastcall: a 64-bit parameter goes on the stack and the next two small ones still take ECX and EDX.
uint32_t XFASTCALL fastcall_wide_first(uint64_t wide, uint32_t a, uint32_t b) {
    g_got.wide = wide;
    g_got.a = a;
    g_got.b = b;
    return 0;
}

uint32_t XCDECL cdecl_two(uint32_t a, uint32_t b) {
    g_got.a = a;
    g_got.b = b;
    return a - b;
}

}  // namespace

TEST_CASE("a stdcall adapter reads its dwords from the stack, returns in EAX and pops them with the return address") {
    test_support::GuestBlock block;
    g_got = {};
    GuestFrame f = frame_with_stack(block, {10, 20, 30});
    const uint32_t esp = f.esp;
    f.ecx = 0xCCCCCCCC;
    f.edx = 0xDDDDDDDD;
    adapter<&three_dwords, CallConv::Stdcall>()(f);
    CHECK(g_got.a == 10);
    CHECK(g_got.b == 20);
    CHECK(g_got.c == 30);
    CHECK(f.eax == 60);
    CHECK(f.esp == esp + 4 + 12);   // RET 0xC
    CHECK(f.ecx == 0xCCCCCCCC);     // the caller's ECX and EDX are untouched
    CHECK(f.edx == 0xDDDDDDDD);
    CHECK(f.returns_float == 0);
}

TEST_CASE("an adapter passes guest pointers and an 8-byte structure by value (KeSetTimer's shape)") {
    test_support::GuestBlock block;
    g_got = {};
    auto& target = block.object<uint32_t>(0xFEEDF00D);
    const uint32_t p = test_support::GuestBlock::addr(&target);
    // DueTime = -10,000,000 (one second, relative): low dword first.
    const int64_t due = -10'000'000;
    GuestFrame f = frame_with_stack(block, {p, uint32_t(uint64_t(due) & 0xFFFFFFFFu), uint32_t(uint64_t(due) >> 32), 0x00ABCDEF});
    const uint32_t esp = f.esp;
    f.eax = 0xFFFFFFFF;
    adapter<&pointer_large_pointer, CallConv::Stdcall>()(f);
    CHECK(g_got.pointed == 0xFEEDF00D);
    CHECK(g_got.large.QuadPart == due);
    CHECK(g_got.c == 0x00ABCDEF);
    CHECK(f.eax == 1);   // a BOOLEAN, zero-extended: the whole EAX is the value
    CHECK(f.esp == esp + 4 + 16);
}

TEST_CASE("a 64-bit result goes in EDX:EAX, and a float argument arrives as its bits") {
    test_support::GuestBlock block;
    g_got = {};
    const float scale = 1.5f;
    uint32_t scale_bits;
    std::memcpy(&scale_bits, &scale, 4);
    GuestFrame f = frame_with_stack(block, {0x89ABCDEF, 0x01234567, scale_bits});
    const uint32_t esp = f.esp;
    adapter<&wide_result, CallConv::Stdcall>()(f);
    CHECK(g_got.wide == 0x0123456789ABCDEFull);
    CHECK(g_got.single == 1.5f);
    CHECK(f.eax == 0x13579BDE);   // 0x0123456789ABCDEF * 2 = 0x02468ACF13579BDE
    CHECK(f.edx == 0x02468ACF);
    CHECK(f.esp == esp + 4 + 12);
}

TEST_CASE("a float result goes in ST0, and a double argument takes two dwords") {
    test_support::GuestBlock block;
    g_got = {};
    const double d = 3.0;
    uint64_t bits;
    std::memcpy(&bits, &d, 8);
    GuestFrame f = frame_with_stack(block, {uint32_t(bits), uint32_t(bits >> 32)});
    const uint32_t esp = f.esp;
    f.eax = 0x12345678;
    adapter<&float_result, CallConv::Stdcall>()(f);
    CHECK(g_got.dbl == 3.0);
    CHECK(f.st0 == 1.5);
    CHECK(f.returns_float == 1);
    CHECK(f.eax == 0x12345678);   // not an integer result: EAX is left alone
    CHECK(f.esp == esp + 4 + 8);
}

TEST_CASE("a byte argument is the low byte of its dword; a void result leaves EAX; a signed byte result is extended") {
    test_support::GuestBlock block;
    g_got = {};
    GuestFrame f = frame_with_stack(block, {0xFFFFFF7F});   // the caller pushed a dword whose low byte is the value
    const uint32_t esp = f.esp;
    f.eax = 0xAAAAAAAA;
    adapter<&no_result, CallConv::Stdcall>()(f);
    CHECK(g_got.byte == 0x7F);
    CHECK(f.eax == 0xAAAAAAAA);
    CHECK(f.esp == esp + 4 + 4);

    GuestFrame g = frame_with_stack(block, {});
    adapter<&negative_byte, CallConv::Stdcall>()(g);
    CHECK(g.eax == 0xFFFFFFFE);   // MOVSX: -2 in all of EAX
}

TEST_CASE("a fastcall adapter takes the first two small parameters from ECX and EDX and pops the rest") {
    test_support::GuestBlock block;
    g_got = {};
    GuestFrame f = frame_with_stack(block, {0x33});
    const uint32_t esp = f.esp;
    f.ecx = 0x11;
    f.edx = 0x22;
    adapter<&fastcall_three, CallConv::Fastcall>()(f);
    CHECK(g_got.a == 0x11);
    CHECK(g_got.b == 0x22);
    CHECK(g_got.c == 0x33);
    CHECK(f.eax == (0x11u ^ 0x22u ^ 0x33u));
    CHECK(f.esp == esp + 4 + 4);   // RET 4: only the stack argument

    GuestFrame k = frame_with_stack(block, {});
    const uint32_t k_esp = k.esp;
    k.ecx = 0xFFFFFF01;   // KfRaiseIrql(1): CL holds the IRQL
    adapter<&fastcall_byte, CallConv::Fastcall>()(k);
    CHECK(g_got.byte == 1);
    CHECK(k.eax == 2);
    CHECK(k.esp == k_esp + 4);   // nothing on the stack but the return address
}

TEST_CASE("a fastcall 64-bit parameter goes on the stack without using up ECX or EDX") {
    test_support::GuestBlock block;
    g_got = {};
    GuestFrame f = frame_with_stack(block, {0x44444444, 0x55555555});
    const uint32_t esp = f.esp;
    f.ecx = 7;
    f.edx = 8;
    adapter<&fastcall_wide_first, CallConv::Fastcall>()(f);
    CHECK(g_got.wide == 0x5555555544444444ull);
    CHECK(g_got.a == 7);
    CHECK(g_got.b == 8);
    CHECK(f.esp == esp + 4 + 8);
}

TEST_CASE("a cdecl adapter leaves its arguments for the caller and pops only the return address") {
    test_support::GuestBlock block;
    g_got = {};
    GuestFrame f = frame_with_stack(block, {9, 4});
    const uint32_t esp = f.esp;
    adapter<&cdecl_two, CallConv::Cdecl>()(f);
    CHECK(g_got.a == 9);
    CHECK(g_got.b == 4);
    CHECK(f.eax == 5);
    CHECK(f.esp == esp + 4);
}

// ---- Portable functions (spec M14-D11): decompiled game code has no convention keyword and takes host pointers and
// references (spec M9-D3), so its adapter takes the guest convention alone and converts guest addresses at the edge.
namespace {

struct Vec {
    float x, y, z;
};

uint32_t g_null_seen = 0;

float portable_pointers(const Vec* in, Vec& out, uint32_t* maybe) {
    out.x = in->x * 2;
    out.y = in->y * 2;
    out.z = in->z * 2;
    g_null_seen = maybe == nullptr ? 1 : 0;
    return in->x + in->y + in->z;
}

// A thiscall method: `this` in ECX, the rest on the stack, popped by the callee (spec M12-D4).
uint32_t portable_method(Vec* self, uint32_t a, uint32_t b) {
    self->x = float(a);
    return a * 10 + b;
}

Vec* portable_pick(Vec* a, Vec* b, uint32_t which) {
    return which == 0 ? a : which == 1 ? b : nullptr;
}

}  // namespace

TEST_CASE("a portable function's adapter passes host pointers and references, and a null guest address as nullptr") {
    test_support::GuestBlock block;
    auto& in = block.object<Vec>(Vec{1.0f, 2.0f, 3.0f});
    auto& out = block.object<Vec>(Vec{});
    GuestFrame f = frame_with_stack(block, {test_support::GuestBlock::addr(&in), test_support::GuestBlock::addr(&out), 0});
    const uint32_t esp = f.esp;
    portable_adapter<&portable_pointers, CallConv::Stdcall>()(f);
    CHECK(out.x == 2.0f);
    CHECK(out.z == 6.0f);
    CHECK(g_null_seen == 1);
    CHECK(f.returns_float == 1);
    CHECK(f.st0 == 6.0);
    CHECK(f.esp == esp + 4 + 12);
}

TEST_CASE("a thiscall adapter takes this from ECX and the rest from the stack, and pops them") {
    test_support::GuestBlock block;
    auto& self = block.object<Vec>(Vec{});
    GuestFrame f = frame_with_stack(block, {7, 3});
    const uint32_t esp = f.esp;
    f.ecx = test_support::GuestBlock::addr(&self);
    f.edx = 0xDDDDDDDD;
    portable_adapter<&portable_method, CallConv::Thiscall>()(f);
    CHECK(self.x == 7.0f);
    CHECK(f.eax == 73);
    CHECK(f.edx == 0xDDDDDDDD);
    CHECK(f.esp == esp + 4 + 8);
}

TEST_CASE("a pointer result goes back as its guest address, and nullptr as 0") {
    test_support::GuestBlock block;
    auto& a = block.object<Vec>(Vec{});
    auto& b = block.object<Vec>(Vec{});
    for (uint32_t which : {0u, 1u, 2u}) {
        GuestFrame f = frame_with_stack(block, {test_support::GuestBlock::addr(&a), test_support::GuestBlock::addr(&b),
                                                which});
        portable_adapter<&portable_pick, CallConv::Cdecl>()(f);
        const uint32_t expected = which == 0   ? test_support::GuestBlock::addr(&a)
                                  : which == 1 ? test_support::GuestBlock::addr(&b)
                                               : 0u;
        CHECK(f.eax == expected);
    }
}

namespace {
uint64_t portable_wide(uint32_t a, uint64_t b) {
    return a + b;
}
double portable_double(float a) {
    return a;
}
void portable_void(uint32_t, uint32_t, uint32_t) {}
}  // namespace

TEST_CASE("a portable function's call shape says which stack bytes the callee pops and where its result is") {
    // What the hybrid host's register-keeping entry copies and keeps (host/patch/register_keeper.cpp), so that the
    // native host can leave the same stack (spec M14-D10).
    constexpr CallShape method = portable_call_shape<&portable_method, CallConv::Thiscall>();
    CHECK(method.stack_bytes == 8);   // a and b; `this` is in ECX
    CHECK(method.callee_pops);
    CHECK(method.result_in_eax);
    CHECK_FALSE(method.result_in_edx);
    constexpr CallShape wide = portable_call_shape<&portable_wide, CallConv::Fastcall>();
    CHECK(wide.stack_bytes == 8);     // b on the stack; a in ECX, EDX unused
    CHECK(wide.result_in_eax);
    CHECK(wide.result_in_edx);
    constexpr CallShape dbl = portable_call_shape<&portable_double, CallConv::Cdecl>();
    CHECK(dbl.stack_bytes == 4);
    CHECK_FALSE(dbl.callee_pops);
    CHECK_FALSE(dbl.result_in_eax);   // ST0
    constexpr CallShape none = portable_call_shape<&portable_void, CallConv::Stdcall>();
    CHECK(none.stack_bytes == 12);
    CHECK(none.callee_pops);
    CHECK_FALSE(none.result_in_eax);
}

namespace {
float g_float_seen = 0;
uint32_t portable_float_first(float t, uint32_t a, uint32_t b) {
    g_float_seen = t;
    return a * 10 + b;
}
uint32_t portable_pointer_after_float(float t, Vec* v, uint32_t a) {
    v->y = t;
    return a;
}
}  // namespace

TEST_CASE("fastcall gives ECX and EDX to integers, pointers and references only, as MSVC does (review M14b I1)") {
    // MSVC's rule (game/hybrid/call_regs.h, fastcall_register_type): a float or a structure goes on the stack and takes
    // no register, so in f(float t, uint32_t a, uint32_t b) `a` is in ECX, `b` in EDX and `t` on the stack.
    test_support::GuestBlock block;
    float t = 2.5f;
    uint32_t t_bits;
    std::memcpy(&t_bits, &t, 4);
    GuestFrame f = frame_with_stack(block, {t_bits});
    const uint32_t esp = f.esp;
    f.ecx = 7;
    f.edx = 3;
    portable_adapter<&portable_float_first, CallConv::Fastcall>()(f);
    CHECK(g_float_seen == 2.5f);
    CHECK(f.eax == 73);
    CHECK(f.esp == esp + 4 + 4);   // the float's dword
    CHECK(portable_call_shape<&portable_float_first, CallConv::Fastcall>().stack_bytes == 4);
}

TEST_CASE("fastcall gives a host pointer a register on a 64-bit host too: it arrives as a 4-byte guest address") {
    test_support::GuestBlock block;
    auto& v = block.object<Vec>(Vec{});
    float t = 1.5f;
    uint32_t t_bits;
    std::memcpy(&t_bits, &t, 4);
    GuestFrame f = frame_with_stack(block, {t_bits});
    const uint32_t esp = f.esp;
    f.ecx = test_support::GuestBlock::addr(&v);
    f.edx = 9;
    portable_adapter<&portable_pointer_after_float, CallConv::Fastcall>()(f);
    CHECK(v.y == 1.5f);
    CHECK(f.eax == 9);
    CHECK(f.esp == esp + 4 + 4);
    CHECK(portable_call_shape<&portable_pointer_after_float, CallConv::Fastcall>().stack_bytes == 4);
}

// Spec M20-D2: decompiled code calling a decompiled function through the guest-call registry passes the arguments as
// dwords, with no guest stack: the word invoker gives each parameter what the adapter would read from the stack and
// the registers, and the result where the adapter puts it, and leaves ESP alone.
TEST_CASE("a portable function called from dwords gets what its adapter would pass, and touches no stack") {
    test_support::GuestBlock block;
    auto& self = block.object<Vec>(Vec{});
    const uint32_t words[] = {7, 3};
    GuestFrame f;
    f.esp = 0x12345678;   // not a stack: the invoker must not read or move it
    f.edx = 0xDDDDDDDD;
    portable_word_invoker<&portable_method, CallConv::Thiscall>()(test_support::GuestBlock::addr(&self), 0, words, f);
    CHECK(self.x == 7.0f);
    CHECK(f.eax == 73);
    CHECK(f.edx == 0xDDDDDDDD);
    CHECK(f.esp == 0x12345678);
    CHECK(portable_call_shape<&portable_method, CallConv::Thiscall>().stack_bytes == sizeof words);

    auto& in = block.object<Vec>(Vec{1.0f, 2.0f, 3.0f});
    auto& out = block.object<Vec>(Vec{});
    const uint32_t pointer_words[] = {test_support::GuestBlock::addr(&in), test_support::GuestBlock::addr(&out), 0};
    GuestFrame g;
    portable_word_invoker<&portable_pointers, CallConv::Stdcall>()(0, 0, pointer_words, g);
    CHECK(out.z == 6.0f);
    CHECK(g_null_seen == 1);
    CHECK(g.returns_float == 1);
    CHECK(g.st0 == 6.0);
}

// Spec M20-D3: decompiled code calls an XDK replacement through the same registry, as a C++ call from dwords: the
// word invoker of a library function (its convention keyword in its type on 32-bit x86) passes what its adapter
// would, here a fastcall's two registers and its stack dword, and a stdcall's 64-bit result in EDX:EAX.
TEST_CASE("an XDK function called from dwords gets what its adapter would pass") {
    GuestFrame f;
    const uint32_t stack[] = {30};
    word_invoker<&fastcall_three, CallConv::Fastcall>()(10, 20, stack, f);
    CHECK(g_got.a == 10);
    CHECK(g_got.b == 20);
    CHECK(g_got.c == 30);
    CHECK(f.eax == (10u ^ 20u ^ 30u));

    float scale = 1.5f;
    uint32_t scale_bits;
    std::memcpy(&scale_bits, &scale, 4);
    const uint32_t wide_words[] = {0x00000005u, 0x00000001u, scale_bits};
    GuestFrame g;
    word_invoker<&wide_result, CallConv::Stdcall>()(0, 0, wide_words, g);
    CHECK(g_got.wide == 0x0000000100000005ull);
    CHECK(g_got.single == 1.5f);
    CHECK(g.eax == 0x0000000Au);
    CHECK(g.edx == 0x00000002u);
    CHECK(xdk_row<&wide_result, CallConv::Stdcall>("wide").direct == word_invoker<&wide_result, CallConv::Stdcall>());
}
