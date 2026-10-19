#include <doctest/doctest.h>
#include <game/recomp/cpu.h>
#include <math/math.h>
#include <matrix/matrix.h>
#include <overrides.h>
#include <rng.h>
#include <typed_game_row.h>

#include <array>
#include <cstring>
#include <utility>
#include <vector>

#include "native_fixture.h"

namespace {
uint32_t sum_arguments(uint32_t a, uint32_t b, uint32_t c) { return a + b + c; }
uint64_t wide_result(uint32_t a) { return (uint64_t(a) << 32) | (a ^ 0x12345678u); }
float float_result(uint32_t a) { return static_cast<float>(a) * 0.25f; }

template <auto Function, xkrnl::CallConv Convention>
void compare_bridge(uint8_t* memory, uint32_t address) {
    using game::recomp::Cpu;
    std::array<uint8_t, 256> initial{};
    for (size_t i = 0; i < initial.size(); ++i) initial[i] = uint8_t(i * 17u + 3u);
    std::memcpy(memory, initial.data(), initial.size());
    const uint32_t arguments[] = {13, 17, 19};
    std::memcpy(memory + 132, arguments, sizeof arguments);
    std::memcpy(initial.data(), memory, initial.size());
    Cpu input{};
    input.eax = 0xAABBCCDD; input.ecx = 23; input.edx = 29;
    input.ebx = 31; input.ebp = 37; input.esi = 41; input.edi = 43;
    input.esp = address + 128;
    input.x87_status = 0x20; input.st0 = 1.25;
    input.xmm[3].lane[1] = 0x87654321;
    Cpu expected = input;
    native::run_game_row(expected, xkrnl::portable_adapter<Function, Convention>(),
                         xkrnl::portable_call_shape<Function, Convention>());
    std::array<uint8_t, 256> expected_memory{};
    std::memcpy(expected_memory.data(), memory, expected_memory.size());
    std::memcpy(memory, initial.data(), initial.size());
    Cpu actual = input;
    native::run_typed_game_row<Function, Convention>(actual);
    CHECK(std::memcmp(&actual, &expected, sizeof actual) == 0);
    CHECK(std::memcmp(memory, expected_memory.data(), expected_memory.size()) == 0);
}
}

TEST_CASE("typed native game rows preserve generic bridge results and guest stack residue") {
    NativeFixture fixture;
    auto* memory = static_cast<uint8_t*>(fixture.block.bytes(260));
    const auto address = test_support::GuestBlock::addr(memory);
    for (uint32_t skew = 0; skew < 4; ++skew) {
        CAPTURE(skew);
        compare_bridge<&sum_arguments, xkrnl::CallConv::Cdecl>(memory + skew, address + skew);
        compare_bridge<&sum_arguments, xkrnl::CallConv::Stdcall>(memory + skew, address + skew);
        compare_bridge<&sum_arguments, xkrnl::CallConv::Fastcall>(memory + skew, address + skew);
        compare_bridge<&wide_result, xkrnl::CallConv::Fastcall>(memory + skew, address + skew);
        compare_bridge<&float_result, xkrnl::CallConv::Cdecl>(memory + skew, address + skew);
    }
}

// --- Every parameter and result kind the adapter converts, through both bridges, with and without an observer -----

namespace {
// Functions of the shapes the override lists use and the conversions adapter.h makes: none, many and 8-byte stack
// arguments, a bool and a pointer in registers, `this` with stack arguments, results in EAX (extended from 16 bits,
// a pointer), EDX:EAX and ST0, and none.
uint32_t g_sink = 0;
void no_arguments() { g_sink += 1; }
void two_arguments(uint32_t a, uint32_t b) { g_sink = a * 3 + b; }
uint32_t six_arguments(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f) {
    return a ^ (b << 1) ^ (c << 2) ^ (d << 3) ^ (e << 4) ^ (f << 5);
}
double double_argument(double d, uint32_t k) { return d * double(k); }
uint32_t bool_argument(bool b, uint32_t k) { return b ? k : ~k; }   // the low byte of its dword decides
int16_t signed_result(uint32_t a) { return int16_t(a); }           // sign-extended into EAX
uint64_t wide_with_stack(uint32_t a, uint32_t b, uint32_t c) { return (uint64_t(a ^ b) << 32) | (b + c); }
float min_of(float a, float b) { return a < b ? a : b; }
// A pointer in and out: the result is a guest address, written through the parameter.
uint32_t* pointer_result(uint32_t* p, uint32_t k) {
    p[0] += k;
    return p + 1;
}
// A method: `this` in ECX, then a dword and a float on the stack; writes its object.
uint32_t method(uint32_t* self, uint32_t a, float f) {
    self[0] = a + uint32_t(int32_t(f));
    return self[0] ^ 0x5A5A5A5Au;
}
// A function whose output lands on its own argument copy: the bridge's zero of that copy must follow the call.
void write_over_copy(uint32_t* out, uint32_t value) { *out = value; }

// What an observer saw: each write's address and the dword there before it.
struct Write {
    uint32_t address, before;
    bool operator==(const Write& other) const { return address == other.address && before == other.before; }
};
std::vector<Write> g_writes;
void record_write(uint32_t address, uint32_t size) {
    CHECK(size == 4);
    g_writes.push_back({address, game::recomp::load32(address)});
}
struct HookScope {
    game::recomp::WriteHook prior = game::recomp::g_write_hook;
    ~HookScope() { game::recomp::g_write_hook = prior; }
};

// The guest block the shape tests run in: ESP at +256, the arguments above it, the object and pointer targets at
// +512. Stack arguments and ECX/EDX are given as dwords; `object` asks for ECX (and the first stack dword when
// `object_on_stack`) to be the address of the object at +512.
struct Shape {
    uint32_t ecx = 23, edx = 29;
    uint32_t stack[8] = {13, 17, 19, 0x3FF80000u, 7, 11, 0, 0};
    bool object_in_ecx = false;
    bool object_on_stack = false;
    // The first stack dword: the address of the last argument's copy, which the keeper zeroes after the call when the
    // callee pops its arguments.
    bool copy_target_on_stack = false;
};

struct Outcome {
    game::recomp::Cpu cpu;
    std::vector<uint8_t> memory;
    std::vector<Write> writes;
    uint32_t sink;
};

enum class Run { Generic, Typed, Unobserved };

template <auto F, xkrnl::CallConv C>
Outcome run_shape(uint8_t* memory, uint32_t address, const Shape& shape, Run run, bool observe) {
    constexpr size_t kBytes = 1024;
    for (size_t i = 0; i < kBytes; ++i) memory[i] = uint8_t(i * 29u + 7u);
    const uint32_t esp = address + 256;
    const uint32_t object = address + 512;
    uint32_t stack[8];
    std::memcpy(stack, shape.stack, sizeof stack);
    if (shape.object_on_stack) stack[0] = object;
    if (shape.copy_target_on_stack) {
        // The copies end below the keeper's saved registers (two dwords, three when the result is not in EAX).
        constexpr xkrnl::CallShape s = xkrnl::portable_call_shape<F, C>();
        stack[0] = esp - (s.result_in_eax ? 8 : 12) - 4;
    }
    game::recomp::store32(esp, 0x00ABCDEF);   // the caller's return address
    for (uint32_t i = 0; i < 8; ++i) game::recomp::store32(esp + 4 + 4 * i, stack[i]);
    game::recomp::Cpu c{};
    c.eax = 0xAABBCCDD;
    c.ecx = shape.object_in_ecx ? object : shape.ecx;
    c.edx = shape.edx;
    c.ebx = 31; c.ebp = 37; c.esi = 41; c.edi = 43;
    c.esp = esp;
    c.x87_status = 0x20; c.st0 = 1.25; c.returns_float = 1;
    c.xmm[3].lane[1] = 0x87654321;
    g_sink = 0;
    g_writes.clear();
    HookScope hook;
    game::recomp::g_write_hook = observe ? &record_write : nullptr;
    if (run == Run::Generic)
        native::run_game_row(c, xkrnl::portable_adapter<F, C>(), xkrnl::portable_call_shape<F, C>());
    else if (run == Run::Typed)
        native::run_typed_game_row<F, C>(c);
    else
        native::run_unobserved_typed_game_row<F, C>(c);
    game::recomp::g_write_hook = nullptr;
    return {c, std::vector<uint8_t>(memory, memory + kBytes), g_writes, g_sink};
}

template <auto F, xkrnl::CallConv C>
void compare_shape(uint8_t* memory, uint32_t address, const Shape& shape = {}) {
    const Outcome generic = run_shape<F, C>(memory, address, shape, Run::Generic, false);
    const Outcome typed = run_shape<F, C>(memory, address, shape, Run::Typed, false);
    const Outcome unobserved = run_shape<F, C>(memory, address, shape, Run::Unobserved, false);
    CHECK(std::memcmp(&typed.cpu, &generic.cpu, sizeof generic.cpu) == 0);
    CHECK(std::memcmp(&unobserved.cpu, &generic.cpu, sizeof generic.cpu) == 0);
    CHECK(typed.memory == generic.memory);
    CHECK(unobserved.memory == generic.memory);
    CHECK(typed.sink == generic.sink);
    // With an observer the typed bridge makes the generic bridge's writes, in its order, each seen before it lands.
    // run_typed_game_row then runs run_game_row itself, so this half checks only that dispatch; the checks above, with
    // no observer, are the ones that run the compile-time body (Direct<F, C>). No jsrf-native code installs an
    // observer today: only the hybrid host's --ab recompiled does, and jsrf.exe does not link these bridges.
    const Outcome generic_observed = run_shape<F, C>(memory, address, shape, Run::Generic, true);
    const Outcome typed_observed = run_shape<F, C>(memory, address, shape, Run::Typed, true);
    CHECK(std::memcmp(&typed_observed.cpu, &generic.cpu, sizeof generic.cpu) == 0);
    CHECK(typed_observed.memory == generic.memory);
    CHECK_FALSE(generic_observed.writes.empty());
    CHECK(typed_observed.writes == generic_observed.writes);
}
}  // namespace

TEST_CASE("typed game rows leave what the generic bridge leaves for every parameter and result kind") {
    using xkrnl::CallConv;
    NativeFixture fixture;
    auto* memory = static_cast<uint8_t*>(fixture.block.bytes(1024 + 4));
    const uint32_t address = test_support::GuestBlock::addr(memory);
    for (uint32_t skew = 0; skew < 4; ++skew) {
        CAPTURE(skew);
        uint8_t* m = memory + skew;
        const uint32_t a = address + skew;
        compare_shape<&no_arguments, CallConv::Cdecl>(m, a);
        compare_shape<&two_arguments, CallConv::Cdecl>(m, a);
        compare_shape<&two_arguments, CallConv::Stdcall>(m, a);
        compare_shape<&two_arguments, CallConv::Fastcall>(m, a);   // both in registers: no stack arguments
        compare_shape<&six_arguments, CallConv::Cdecl>(m, a);
        compare_shape<&six_arguments, CallConv::Stdcall>(m, a);
        compare_shape<&six_arguments, CallConv::Fastcall>(m, a);
        Shape one_and_a_half;
        one_and_a_half.stack[0] = 0;
        one_and_a_half.stack[1] = 0x3FF80000u;   // 1.5, low dword first
        compare_shape<&double_argument, CallConv::Cdecl>(m, a, one_and_a_half);      // two dwords, then one
        compare_shape<&double_argument, CallConv::Fastcall>(m, a, one_and_a_half);   // a double takes no register
        Shape low_byte_clear;
        low_byte_clear.ecx = 0x100;   // a bool reads the low byte only: false
        compare_shape<&bool_argument, CallConv::Fastcall>(m, a, low_byte_clear);
        compare_shape<&bool_argument, CallConv::Fastcall>(m, a);
        Shape negative;
        negative.ecx = 0x8001;
        compare_shape<&signed_result, CallConv::Fastcall>(m, a, negative);
        compare_shape<&signed_result, CallConv::Stdcall>(m, a);
        compare_shape<&wide_with_stack, CallConv::Stdcall>(m, a);
        compare_shape<&wide_with_stack, CallConv::Fastcall>(m, a);
        Shape floats;
        floats.stack[0] = game::recomp::bits_of(-2.5f);
        floats.stack[1] = game::recomp::bits_of(0.75f);
        compare_shape<&min_of, CallConv::Cdecl>(m, a, floats);
        Shape object_in_ecx;
        object_in_ecx.object_in_ecx = true;
        compare_shape<&pointer_result, CallConv::Fastcall>(m, a, object_in_ecx);
        Shape object_on_stack;
        object_on_stack.object_on_stack = true;
        compare_shape<&pointer_result, CallConv::Cdecl>(m, a, object_on_stack);
        compare_shape<&pointer_result, CallConv::Stdcall>(m, a, object_on_stack);
        Shape this_and_float = object_in_ecx;
        this_and_float.stack[1] = game::recomp::bits_of(-3.75f);
        compare_shape<&method, CallConv::Thiscall>(m, a, this_and_float);
        Shape over_copy;
        over_copy.copy_target_on_stack = true;
        compare_shape<&write_over_copy, CallConv::Stdcall>(m, a, over_copy);
        compare_shape<&write_over_copy, CallConv::Cdecl>(m, a, over_copy);
    }
}

// --- run_unobserved_typed_game_row against both bridges, for each of the attachment simulation's helpers -----------

namespace {
using game::recomp::store32;
using game::recomp::store_f32;

constexpr uint32_t kStackTop = 0x2F0000;   // ESP at the call: the return address, then the stack arguments
constexpr uint32_t kVectors = 0x50000;     // vector i at kVectors + 0x40 * i, four floats each

uint32_t vector_at(uint32_t i) { return kVectors + 0x40 * i; }

// The guest memory every helper may read: the matrix stack, the angle table, rotate_axis's K vector, the RNG state,
// a few vectors. Hand-picked values.
std::vector<uint8_t> helper_memory() {
    std::vector<uint8_t> bytes(0x300000, 0xA5);
    const uintptr_t previous = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
    store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
    store32(game::matrix::kCurrentCell, 0x100040);
    store32(game::matrix::kScratchMatrix, 0xFFFC0);
    store32(game::matrix::kAngleTable, 0x110000);
    store32(0x22E5B0, 0x120000);
    for (uint32_t i = 0; i < 4; ++i) store_f32(0x120000 + i * 4, 1.0f);
    for (uint32_t i = 0; i < 16; ++i) store_f32(0x100040 + i * 4, float(int(i % 7) - 3) / 4);
    for (uint32_t i = 0; i < 4096; ++i) {
        store_f32(0x110000 + i * 8, float(int(i % 31) - 15) / 16);
        store_f32(0x110004 + i * 8, float(int(i % 29) - 14) / 16);
    }
    store32(0x22E58C, 123);
    store_f32(0x1E0E9C, 1.0f / 65536);
    for (uint32_t v = 0; v < 8; ++v)
        for (uint32_t lane = 0; lane < 4; ++lane)
            store_f32(vector_at(v) + lane * 4, float(int(v * 3 + lane) - 5) / 3);
    store32(vector_at(7) + 12, 0x1234);   // rotate_axis's angle, an integer lane
    store32(kStackTop, 0x00ABCDEF);       // the caller's return address
    xmem::set_base(previous);
    return bytes;
}

struct Call {
    uint32_t ecx, edx;
    uint32_t stack[2];   // the stack arguments' dwords, at ESP + 4 and + 8
};

enum class Bridge { Generic, Typed, Unobserved, OnRegisters };

// A native body's registers in locals (host_native/runtime/billboard_group.h): the general registers only.
struct RegisterView {
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
};

game::recomp::Cpu helper_entry(const Call& call) {
    game::recomp::Cpu c{};
    c.eax = 0xAABBCCDD;
    c.ecx = call.ecx;
    c.edx = call.edx;
    c.ebx = 31; c.ebp = 37; c.esi = 41; c.edi = 43;
    c.esp = kStackTop;
    c.st0 = 1.25;
    c.returns_float = 1;
    c.x87_status = 0x20;
    return c;
}

template <auto F, xkrnl::CallConv C>
std::pair<game::recomp::Cpu, std::vector<uint8_t>> call_with(Bridge bridge, const Call& call) {
    std::vector<uint8_t> bytes = helper_memory();
    const uintptr_t previous = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
    store32(kStackTop + 4, call.stack[0]);
    store32(kStackTop + 8, call.stack[1]);
    game::recomp::Cpu c = helper_entry(call);
    if (bridge == Bridge::Generic)
        native::run_game_row(c, xkrnl::portable_adapter<F, C>(), xkrnl::portable_call_shape<F, C>());
    else if (bridge == Bridge::Typed)
        native::run_typed_game_row<F, C>(c);
    else if (bridge == Bridge::Unobserved)
        native::run_unobserved_typed_game_row<F, C>(c);
    else {
        // The view starts with the Cpu's registers and the Cpu's own fields are then spoiled: the bridge must read and
        // write the general registers through the view only. The view is written back afterwards.
        RegisterView r{c.eax, c.ecx, c.edx, c.ebx, c.esp, c.ebp, c.esi, c.edi};
        c.eax = c.ecx = c.edx = c.ebx = c.esp = c.ebp = c.esi = c.edi = 0x5A5A5A5A;
        native::run_unobserved_typed_game_row_on<F, C>(r, c);
        c.eax = r.eax; c.ecx = r.ecx; c.edx = r.edx; c.ebx = r.ebx;
        c.esp = r.esp; c.ebp = r.ebp; c.esi = r.esi; c.edi = r.edi;
    }
    xmem::set_base(previous);
    return {c, bytes};
}

template <auto F, xkrnl::CallConv C>
void compare_bridges(const Call& call) {
    const auto generic = call_with<F, C>(Bridge::Generic, call);
    const auto typed = call_with<F, C>(Bridge::Typed, call);
    const auto unobserved = call_with<F, C>(Bridge::Unobserved, call);
    const auto on_registers = call_with<F, C>(Bridge::OnRegisters, call);
    CHECK(std::memcmp(&typed.first, &generic.first, sizeof(game::recomp::Cpu)) == 0);
    CHECK(std::memcmp(&unobserved.first, &generic.first, sizeof(game::recomp::Cpu)) == 0);
    CHECK(std::memcmp(&on_registers.first, &generic.first, sizeof(game::recomp::Cpu)) == 0);
    CHECK(typed.second == generic.second);
    CHECK(unobserved.second == generic.second);
    CHECK(on_registers.second == generic.second);
}

uint32_t float_bits(float f) { return game::recomp::bits_of(f); }
}  // namespace

TEST_CASE("unobserved typed game rows, on the Cpu or on a body's registers, leave what both other bridges leave, "
          "for each attachment and billboard group helper") {
    using xkrnl::CallConv;
    namespace m = game::math;
    namespace x = game::matrix;
    const uint32_t v0 = vector_at(0), v1 = vector_at(1), v2 = vector_at(2), v7 = vector_at(7);
    // A fastcall with one stack argument copies it to ESP - 16 and zeroes that copy after the call (the keeper's
    // return address moved over it): an output there must end up zero on every bridge, so the zero follows the call.
    const uint32_t over_copy = kStackTop - 16;
    compare_bridges<&game::rng_next_unit, CallConv::Cdecl>({0, 0, {0, 0}});
    compare_bridges<&m::add, CallConv::Fastcall>({v0, v1, {v2, 0}});
    compare_bridges<&m::add, CallConv::Fastcall>({v1, v1, {v1, 0}});          // every operand the same
    compare_bridges<&m::add, CallConv::Fastcall>({over_copy, v1, {v2, 0}});   // the output over the argument copy
    compare_bridges<&m::normalize, CallConv::Fastcall>({v0, v1, {0, 0}});
    compare_bridges<&m::normalize, CallConv::Fastcall>({v1, v1, {0, 0}});
    compare_bridges<&m::normalize_and_length, CallConv::Fastcall>({v0, v2, {0, 0}});
    compare_bridges<&m::subtract, CallConv::Fastcall>({v0, v1, {v2, 0}});
    compare_bridges<&m::subtract, CallConv::Fastcall>({over_copy, v2, {v1, 0}});
    compare_bridges<&m::distance, CallConv::Fastcall>({v1, v2, {0, 0}});
    compare_bridges<&m::normalize_to, CallConv::Fastcall>({v0, v2, {float_bits(2.5f), 0}});
    compare_bridges<&m::sin_of, CallConv::Fastcall>({0x2345, 0, {0, 0}});
    compare_bridges<&m::round_float, CallConv::Cdecl>({0, 0, {float_bits(2.5f), 0}});
    compare_bridges<&m::round_float, CallConv::Cdecl>({0, 0, {float_bits(-7.75f), 0}});   // a negative EAX
    compare_bridges<&m::length, CallConv::Fastcall>({v2, 0, {0, 0}});
    compare_bridges<&m::add_scaled_in_place, CallConv::Fastcall>({v0, v1, {float_bits(0.75f), 0}});
    compare_bridges<&m::add_scaled_in_place, CallConv::Fastcall>({over_copy, v1, {float_bits(0.75f), 0}});
    compare_bridges<&x::store, CallConv::Fastcall>({0x60000, 0, {0, 0}});
    compare_bridges<&x::push, CallConv::Cdecl>({0, 0, {0, 0}});
    compare_bridges<&x::push_identity, CallConv::Cdecl>({0, 0, {0, 0}});
    compare_bridges<&x::pop, CallConv::Cdecl>({0, 0, {0, 0}});
    compare_bridges<&x::translate_by, CallConv::Fastcall>({v1, 0, {0, 0}});
    compare_bridges<&x::transform_point, CallConv::Fastcall>({v0, v1, {0, 0}});
    compare_bridges<&x::transform_point, CallConv::Fastcall>({v1, v1, {0, 0}});
    compare_bridges<&x::transform_vector, CallConv::Fastcall>({v0, v2, {0, 0}});
    compare_bridges<&x::rotate_axis, CallConv::Fastcall>({v7, 0, {0, 0}});
    // The billboard group's other two (plan Task T6.2): an angle in ECX, and a float whose result is ST0.
    compare_bridges<&x::rotate_y, CallConv::Fastcall>({0x00009234, 0, {0, 0}});
    compare_bridges<&m::absolute, CallConv::Cdecl>({0, 0, {float_bits(-7.75f), 0}});
    compare_bridges<&m::absolute, CallConv::Cdecl>({0, 0, {0x7FC00001u, 0}});
}

TEST_CASE("unobserved typed game rows: the comparison sees a missing argument-copy zero") {
    // Negative control: the generic bridge given a shape whose callee leaves its stack argument (wrongly, for this
    // fastcall) skips the post-call zero and pops less, and the comparison must see both.
    using xkrnl::CallConv;
    const Call call{vector_at(0), vector_at(1), {game::recomp::bits_of(0.75f), 0}};
    const auto right = call_with<&game::math::add_scaled_in_place, CallConv::Fastcall>(Bridge::Unobserved, call);
    std::vector<uint8_t> bytes = helper_memory();
    const uintptr_t previous = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
    store32(kStackTop + 4, call.stack[0]);
    store32(kStackTop + 8, call.stack[1]);
    game::recomp::Cpu c = helper_entry(call);
    xkrnl::CallShape wrong = xkrnl::portable_call_shape<&game::math::add_scaled_in_place, CallConv::Fastcall>();
    wrong.callee_pops = false;
    native::run_game_row(c, xkrnl::portable_adapter<&game::math::add_scaled_in_place, CallConv::Fastcall>(), wrong);
    xmem::set_base(previous);
    CHECK(bytes != right.second);
    CHECK(c.esp != right.first.esp);
}
