// A host-only microbenchmark of a decompiled function's call from translated code (spec M18-D7, T5.1), not a test: the
// generic bridge (a dispatch slot running bridge<I>, native::run_game_row and the row's adapter through a pointer)
// against the row's compile-time bridge (native::run_typed_game_row<F, C> in the slot), for the rows the M18 T6
// profile found crossed most often in the heavy window and the Dogenzaka stage. Each call is made as translated code
// makes it: the stack arguments and the return address pushed, the slot read and called, the caller's own pop. Last,
// an XDK replacement's crossing (bridge<I> and native::run_adapter).
//
// It also times each function called directly from C++, which is what is left when a bridge costs nothing. The
// results are nanoseconds a call, the fastest of several runs; pin it to one core (taskset -c <n>) on a busy machine.
// No game data is used: the guest memory is a buffer of hand-picked values. Build an optimized configuration with
// `cmake --build <build> --target bridge_bench` (not part of the default build); the M18 T5.1 figures are in spec M18-D7.
//
//   bridge_bench [calls]
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <game/recomp/cpu.h>
#include <game/recomp/runtime.h>
#include <overrides.h>
#include <typed_game_row.h>
#include <xkrnl/adapter.h>
#include <xmem/guest.h>

#include "math/math.h"
#include "matrix/matrix.h"

namespace {

using game::recomp::Cpu;
using xkrnl::CallConv;

constexpr uint32_t kGuestBytes = 0x300000;
constexpr uint32_t kStackTop = 0x2F0000;      // the translated caller's ESP before it pushes anything
constexpr uint32_t kMatrices = 0x100040;      // the matrix stack's cells
constexpr uint32_t kVectors = 0x50000;        // two vectors for the point and distance rows
constexpr uint32_t kReturnAddress = 0x0001ABCDu;

// The guest memory the rows read: the matrix stack (game/src/matrix/matrix.h), two vectors.
void fill_guest_memory() {
    using game::recomp::store32;
    using game::recomp::store_f32;
    store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
    store32(game::matrix::kCurrentCell, kMatrices);
    for (uint32_t i = 0; i < 16; ++i) store_f32(kMatrices + 4 * i, float(int(i % 7) - 3) / 4);
    for (uint32_t i = 0; i < 4; ++i) {
        store_f32(kVectors + 4 * i, float(i) + 0.5f);
        store_f32(kVectors + 0x40 + 4 * i, float(i) * -1.25f);
    }
}

// The translation's table: one entry, with a slot, per row the benchmark overrides (no translated body runs).
void no_translation(Cpu&) { std::abort(); }

// The arguments a call passes: ECX, EDX and the stack dwords.
struct Call {
    uint32_t ecx, edx;
    uint32_t stack[3];
};

uint32_t bits(float f) { return game::recomp::bits_of(f); }

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// One call made as translated code makes it (tools/recomp: JSRF_RC_CALL over DirectMemory): push the stack arguments,
// right to left, and the return address, run the slot's current function, and pop the arguments when the callee
// leaves them (cdecl). The pushes go through the base held in a local, as a native build's translation does.
template <uint32_t Words, bool CallerPops>
void call_slot(Cpu& c, uint8_t* base, game::recomp::Function* slot, const Call& call) {
    c.ecx = call.ecx;
    c.edx = call.edx;
    for (uint32_t w = Words; w-- > 0;) {
        c.esp -= 4;
        std::memcpy(base + c.esp, &call.stack[w], 4);
    }
    c.esp -= 4;
    std::memcpy(base + c.esp, &kReturnAddress, 4);
    (*slot)(c);
    if (CallerPops) c.esp += 4 * Words;
    // The compiler must not drop or merge the calls.
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

Cpu caller_registers() {
    Cpu c{};
    c.esp = kStackTop;
    c.ebx = 31; c.ebp = 37; c.esi = 41; c.edi = 43;
    return c;
}

void check_stack(const Cpu& c) {
    if (c.esp == kStackTop) return;
    std::fprintf(stderr, "bridge_bench: ESP 0x%08X after the calls, expected 0x%08X\n", unsigned(c.esp),
                 unsigned(kStackTop));
    std::exit(1);
}

// Nanoseconds a call of one slot.
template <uint32_t Words, bool CallerPops>
double time_slot(game::recomp::Function* slot, const Call& call, size_t calls) {
    Cpu c = caller_registers();
    uint8_t* const base = xmem::host<uint8_t>(0);
    const auto start = std::chrono::steady_clock::now();
    for (size_t i = 0; i < calls; ++i) call_slot<Words, CallerPops>(c, base, slot, call);
    const double elapsed = seconds_since(start);
    check_stack(c);
    return elapsed * 1e9 / double(calls);
}

// Nanoseconds a call of two no-argument cdecl slots called in turn (matrix::push then matrix::pop, which leave the
// matrix stack where it was).
double time_pair(game::recomp::Function* first, game::recomp::Function* second, size_t calls) {
    Cpu c = caller_registers();
    uint8_t* const base = xmem::host<uint8_t>(0);
    const Call none{0, 0, {0, 0, 0}};
    const auto start = std::chrono::steady_clock::now();
    for (size_t i = 0; i < calls; ++i) {
        call_slot<0, true>(c, base, first, none);
        call_slot<0, true>(c, base, second, none);
    }
    const double elapsed = seconds_since(start);
    check_stack(c);
    return elapsed * 1e9 / double(2 * calls);
}

struct Result {
    const char* name;
    double direct, generic, typed;
};

constexpr int kRuns = 7;   // each figure is the fastest of this many timings

game::recomp::Function* slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return entries[i].slot;
    std::abort();
}

// Puts the row's generic bridge (bridge<I>, run_game_row, the adapter) or its compile-time bridge in its slot.
template <auto F, CallConv C>
void install(uint32_t address, bool typed) {
    const bool ok = typed ? native::override_with_game_row(address, xkrnl::portable_adapter<F, C>(),
                                                           xkrnl::portable_call_shape<F, C>(),
                                                           &native::run_typed_game_row<F, C>)
                          : native::override_with_game_row(address, xkrnl::portable_adapter<F, C>(),
                                                           xkrnl::portable_call_shape<F, C>());
    if (!ok) std::abort();
}

// One row: its direct C++ call, then its generic and its compile-time bridge through the slot.
template <auto F, CallConv C, uint32_t Words, typename Direct>
Result bench(const char* name, uint32_t address, const Call& call, size_t calls, Direct direct) {
    constexpr bool kCallerPops = C == CallConv::Cdecl;
    Result r{name, 1e30, 1e30, 1e30};
    game::recomp::Function* slot = slot_of(address);
    for (int run = 0; run < kRuns; ++run) {
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) {
            direct();
            std::atomic_signal_fence(std::memory_order_seq_cst);
        }
        const double d = seconds_since(start) * 1e9 / double(calls);
        if (d < r.direct) r.direct = d;
        for (const bool typed : {false, true}) {
            native::clear_overrides();
            install<F, C>(address, typed);
            const double t = time_slot<Words, kCallerPops>(slot, call, calls);
            double& best = typed ? r.typed : r.generic;
            if (t < best) best = t;
        }
    }
    native::clear_overrides();
    return r;
}

// matrix::push and matrix::pop, called in turn.
Result bench_push_pop(size_t calls) {
    namespace x = game::matrix;
    constexpr uint32_t kPush = 0x001BA9C0, kPop = 0x001BAA50;
    Result r{"matrix::push + pop", 1e30, 1e30, 1e30};
    for (int run = 0; run < kRuns; ++run) {
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) {
            x::push();
            x::pop();
            std::atomic_signal_fence(std::memory_order_seq_cst);
        }
        const double d = seconds_since(start) * 1e9 / double(2 * calls);
        if (d < r.direct) r.direct = d;
        for (const bool typed : {false, true}) {
            native::clear_overrides();
            install<&x::push, CallConv::Cdecl>(kPush, typed);
            install<&x::pop, CallConv::Cdecl>(kPop, typed);
            const double t = time_pair(slot_of(kPush), slot_of(kPop), calls);
            double& best = typed ? r.typed : r.generic;
            if (t < best) best = t;
        }
    }
    native::clear_overrides();
    return r;
}

// An XDK replacement's crossing (bridge<I> and run_adapter, spec M14-D7): a stdcall host function of two dwords,
// standing in for the D3D and DSOUND replacements the game calls about 5,000 times a tick in the heavy window.
volatile uint32_t g_host_sink = 0;
uint32_t host_function(uint32_t a, uint32_t b) {
    g_host_sink = a ^ b;
    return a + b;
}
constexpr uint32_t kHostFunction = 0x00180000;

Result bench_adapter(size_t calls) {
    Result r{"xdk adapter (run_adapter)", 1e30, 1e30, 0};
    game::recomp::Function* slot = slot_of(kHostFunction);
    const Call call{0, 0, {7, 9, 0}};
    for (int run = 0; run < kRuns; ++run) {
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) {
            host_function(7, 9);
            std::atomic_signal_fence(std::memory_order_seq_cst);
        }
        const double d = seconds_since(start) * 1e9 / double(calls);
        if (d < r.direct) r.direct = d;
        native::clear_overrides();
        if (!native::override_with_adapter(kHostFunction,
                                           xkrnl::portable_adapter<&host_function, CallConv::Stdcall>()))
            std::abort();
        const double t = time_slot<2, false>(slot, call, calls);
        if (t < r.generic) r.generic = t;
    }
    native::clear_overrides();
    return r;
}

volatile float g_float_sink = 0;
volatile int32_t g_int_sink = 0;

}  // namespace

int main(int argc, char** argv) {
    const size_t calls = argc > 1 ? size_t(std::strtoull(argv[1], nullptr, 10)) : size_t(5000000);
    std::vector<uint8_t> memory(kGuestBytes, 0);
    xmem::set_base(reinterpret_cast<uintptr_t>(memory.data()));
    fill_guest_memory();

    // The rows' addresses, sorted, each with a slot: the shape of the generated recomp_dispatch.cpp.
    static const uint32_t kAddresses[] = {0x0014C530, 0x0014C690, 0x0014C6A0, 0x0014C7F0, 0x0014C850,
                                          0x0014C870, 0x0014CCA0, kHostFunction, 0x001BA8A0, 0x001BA9C0,
                                          0x001BAA50, 0x001BAAA0, 0x001BAB20};
    constexpr size_t kRows = sizeof kAddresses / sizeof kAddresses[0];
    static game::recomp::Function slots[kRows];
    static game::recomp::DispatchEntry table[kRows];
    for (size_t i = 0; i < kRows; ++i) {
        slots[i] = &no_translation;
        table[i] = game::recomp::DispatchEntry{kAddresses[i], &no_translation, 3u, &slots[i], 0u, 0u};
    }
    game::recomp::set_dispatch(table, kRows, "");

    namespace m = game::math;
    namespace x = game::matrix;
    const float a = 1.75f, b = -0.5f;
    auto* v0 = xmem::host<x::Vector3>(kVectors);
    auto* v1 = xmem::host<x::Vector3>(kVectors + 0x40);
    std::vector<Result> results;
    // The heavy window's most frequent rows (T6 profile, section 5), as their callers call them.
    results.push_back(bench<&m::max_float, CallConv::Cdecl, 2>("math::max_float", 0x0014C850,
                                                               {0, 0, {bits(a), bits(b), 0}}, calls,
                                                               [&] { g_float_sink = m::max_float(a, b); }));
    results.push_back(bench<&m::min_float, CallConv::Cdecl, 2>("math::min_float", 0x0014C870,
                                                               {0, 0, {bits(a), bits(b), 0}}, calls,
                                                               [&] { g_float_sink = m::min_float(a, b); }));
    results.push_back(bench<&m::round_float, CallConv::Cdecl, 1>("math::round_float", 0x0014C690,
                                                                 {0, 0, {bits(a), 0, 0}}, calls,
                                                                 [&] { g_int_sink = m::round_float(a); }));
    results.push_back(bench<&m::truncate_float, CallConv::Cdecl, 1>("math::truncate_float", 0x0014C6A0,
                                                                    {0, 0, {bits(a), 0, 0}}, calls,
                                                                    [&] { g_int_sink = m::truncate_float(a); }));
    results.push_back(bench<&m::clamp_float, CallConv::Cdecl, 3>(
        "math::clamp_float", 0x0014CCA0, {0, 0, {bits(a), bits(b), bits(1.0f)}}, calls,
        [&] { g_float_sink = m::clamp_float(a, b, 1.0f); }));
    results.push_back(bench<&m::absolute, CallConv::Cdecl, 1>("math::absolute", 0x0014C7F0,
                                                              {0, 0, {bits(b), 0, 0}}, calls,
                                                              [&] { g_float_sink = m::absolute(b); }));
    results.push_back(bench<&m::distance, CallConv::Fastcall, 0>(
        "math::distance", 0x0014C530, {kVectors, kVectors + 0x40, {0, 0, 0}}, calls,
        [&] { g_float_sink = m::distance(v0, v1); }));
    results.push_back(bench<&x::transform_point, CallConv::Fastcall, 0>(
        "matrix::transform_point", 0x001BAB20, {kVectors + 0x80, kVectors, {0, 0, 0}}, calls,
        [&] { x::transform_point(xmem::host<x::Vector3>(kVectors + 0x80), v0); }));
    results.push_back(bench<&x::translate_by, CallConv::Fastcall, 0>(
        "matrix::translate_by", 0x001BAAA0, {kVectors + 0x40, 0, {0, 0, 0}}, calls,
        [&] { x::translate_by(v1); }));
    results.push_back(bench<&x::load_identity, CallConv::Cdecl, 0>("matrix::load_identity", 0x001BA8A0,
                                                                   {0, 0, {0, 0, 0}}, calls,
                                                                   [&] { x::load_identity(); }));
    results.push_back(bench_push_pop(calls));
    std::printf("%-26s %10s %10s %10s %10s %8s\n", "row", "direct ns", "generic ns", "typed ns", "saved ns", "ratio");
    double generic_overhead = 0, typed_overhead = 0;
    for (const Result& r : results) {
        std::printf("%-26s %10.2f %10.2f %10.2f %10.2f %8.2f\n", r.name, r.direct, r.generic, r.typed,
                    r.generic - r.typed, (r.typed - r.direct) / (r.generic - r.direct));
        generic_overhead += r.generic - r.direct;
        typed_overhead += r.typed - r.direct;
    }
    std::printf("mean bridge cost over the direct call: generic %.2f ns, typed %.2f ns (typed/generic %.2f)\n",
                generic_overhead / double(results.size()), typed_overhead / double(results.size()),
                typed_overhead / generic_overhead);
    const Result adapter = bench_adapter(calls);
    std::printf("%-26s %10.2f %10.2f   (stdcall, two dwords: %.2f ns over the direct call)\n", adapter.name,
                adapter.direct, adapter.generic, adapter.generic - adapter.direct);
    return 0;
}
