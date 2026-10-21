#pragma once
// Calls from decompiled code to guest functions it cannot name at compile time (spec M20-D2, the registry M9-D4
// deferred): a virtual call (`MOV reg,[ECX]; CALL [reg+slot]`), a callback through a function pointer, or a call of a
// function that is not decompiled yet. The portable core has no translation and no x86 code of its own, so it calls
// them through this table, as it calls the kernel through game::kernel (spec M11-D2):
//   - jsrf-native runs a decompiled row directly when the target is one, the call's shape matches and the row is the
//     one selected there (no guest stack touched: no bridge), and otherwise the translation on the thread's Cpu
//     (host_native/runtime/guest_service.cpp);
//   - the hybrid host calls the original, or the replacement patched over it, through xkrnl::call_guest_regs;
//   - unit tests install a fake that records the calls.
// A call keeps the original's order with respect to the caller's other effects: the arguments are evaluated and the
// vtable read before the call, as the x86 code reads them before it pushes and calls.
#include <xmem/guest.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace game::guest {

// The original's calling convention at the call site: who passes what in ECX and EDX, and who pops the stack
// arguments (the service needs it for the translated path; a direct row must have the same).
enum class Convention : uint8_t { Cdecl, Stdcall, Fastcall, Thiscall };

// Where the caller reads the result: nowhere, EAX, EDX:EAX, or the x87's ST0 (a float or double, popped).
enum class ResultKind : uint8_t { None, Eax, EdxEax, Float };

// A buffer the callee reads or writes through a pointer argument: the original passes the address of a local on its
// stack (a vector the callee fills in, a record it updates). Decompiled code keeps such a local in host memory, which
// has no guest address, so the call names it here: before the call a block of guest memory is reserved on the thread's
// guest stack (16-byte aligned), `bytes` of `data` are copied into it and the argument dword `arg` is replaced by its
// address; after the call the block is copied back into `data` and released. The stack layout the callee sees is not the
// original's (the block lies above the arguments, not in the caller's frame); runs are compared with --stack-scrub.
struct Scratch {
    uint32_t arg = 0;         // the index in Call::args of the dword to replace
    void* data = nullptr;     // the caller's copy, `bytes` long
    uint32_t bytes = 0;
};

constexpr uint32_t kMaxCallArgs = 16;
constexpr uint32_t kMaxCallScratch = 4;

struct Call {
    xmem::GuestAddr target = 0;
    Convention convention = Convention::Cdecl;
    ResultKind result = ResultKind::Eax;
    uint32_t ecx = 0;                 // thiscall's `this`, fastcall's first argument
    uint32_t edx = 0;                 // fastcall's second argument
    const uint32_t* args = nullptr;   // the stack argument dwords, the first argument first
    uint32_t count = 0;
    const Scratch* scratch = nullptr;   // buffers for out-parameters (see Scratch); the service never sees them: call()
    uint32_t scratch_count = 0;         // resolves them into guest addresses in `args` first
};

struct Returned {
    uint32_t eax = 0;
    uint32_t edx = 0;
    double st0 = 0;   // with ResultKind::Float
};

// What a service decided for one target, convention and stack-dword count (see Services::resolve): `run` makes such a
// call with `context`, without asking the service again. An entry is immutable once published (call() swaps a pointer
// to a new one), so a thread never sees one half written; one resolved under an older generation is not used.
struct Resolved {
    xmem::GuestAddr target = 0;
    Convention convention = Convention::Cdecl;
    uint32_t count = 0;
    uint32_t generation = 0;
    Returned (*run)(const void* context, const Call& call) = nullptr;
    const void* context = nullptr;
};

struct Services {
    Returned (*call)(const Call& call) = nullptr;
    // Scratch blocks (see Scratch): reserve `bytes` of guest memory on the calling thread's guest stack, 16-byte
    // aligned, and return its address and a cookie; release gives it back, blocks in the reverse order they were
    // reserved. A host without them cannot make a call that names a Scratch.
    xmem::GuestAddr (*scratch_reserve)(uint32_t bytes, uint32_t* cookie) = nullptr;
    void (*scratch_release)(uint32_t cookie) = nullptr;
    // Optional, for speed (2026-10-21: the title's game thread spent about 3 ms a frame in the registry's lookup on the
    // PS Vita): fills `out` with how a call of this shape is made, or returns false when it must ask every time. The
    // answer holds while `*generation` keeps the value it had (a host bumps it whenever what a target runs changes).
    bool (*resolve)(const Call& call, Resolved& out) = nullptr;
    const uint32_t* generation = nullptr;
};

// Installs `services` (nullptr to clear). Each host installs it once at boot, before any game code runs.
void set_services(const Services* services);
const Services* services();

namespace detail {
inline const Services* g_services = nullptr;
// The resolved calls, by target (a function's start is 16-byte aligned in this XBE, so the bits above 4 spread them).
constexpr uint32_t kResolvedBuckets = 512;
inline std::atomic<const Resolved*> g_resolved[kResolvedBuckets] = {};
Returned call_slow(const Call& call);
}  // namespace detail

// The call. Stops the program, through game::kernel's fatal service, when no service is installed. A call of a shape
// the service resolved before, under the current generation, goes straight to what it resolved.
inline Returned call(const Call& c) {
    const Services* s = detail::g_services;
    if (s && s->generation && c.scratch_count == 0) {
        const Resolved* r = detail::g_resolved[(c.target >> 4) & (detail::kResolvedBuckets - 1)].load(
            std::memory_order_acquire);
        if (r && r->target == c.target && r->generation == *s->generation && r->convention == c.convention &&
            r->count == c.count)
            return r->run(r->context, c);
    }
    return detail::call_slow(c);
}

// The target of a virtual call: the dword at [[self] + slot], read as the original reads it before the call.
inline xmem::GuestAddr virtual_target(xmem::GuestAddr self, uint32_t slot) {
    uint32_t vtable = 0, target = 0;
    std::memcpy(&vtable, xmem::host<uint8_t>(self), 4);
    std::memcpy(&target, xmem::host<uint8_t>(vtable + slot), 4);
    return target;
}

namespace detail {
inline Returned simple_call(xmem::GuestAddr target, Convention convention, uint32_t ecx, uint32_t edx,
                            std::initializer_list<uint32_t> args, std::initializer_list<Scratch> scratch) {
    Call c;
    c.target = target;
    c.convention = convention;
    c.ecx = ecx;
    c.edx = edx;
    c.args = args.begin();
    c.count = uint32_t(args.size());
    c.scratch = scratch.begin();
    c.scratch_count = uint32_t(scratch.size());
    return call(c);
}
}  // namespace detail

// Shorthands for the common shapes, each returning EAX. `scratch` names the buffers of out-parameters (see Scratch).
inline uint32_t thiscall(xmem::GuestAddr target, xmem::GuestAddr self, std::initializer_list<uint32_t> args = {},
                         std::initializer_list<Scratch> scratch = {}) {
    return detail::simple_call(target, Convention::Thiscall, self, 0, args, scratch).eax;
}
inline uint32_t call_stdcall(xmem::GuestAddr target, std::initializer_list<uint32_t> args = {},
                             std::initializer_list<Scratch> scratch = {}) {
    return detail::simple_call(target, Convention::Stdcall, 0, 0, args, scratch).eax;
}
inline uint32_t call_cdecl(xmem::GuestAddr target, std::initializer_list<uint32_t> args = {},
                           std::initializer_list<Scratch> scratch = {}) {
    return detail::simple_call(target, Convention::Cdecl, 0, 0, args, scratch).eax;
}
inline uint32_t call_fastcall(xmem::GuestAddr target, uint32_t ecx, uint32_t edx,
                              std::initializer_list<uint32_t> args = {}, std::initializer_list<Scratch> scratch = {}) {
    return detail::simple_call(target, Convention::Fastcall, ecx, edx, args, scratch).eax;
}

}  // namespace game::guest
