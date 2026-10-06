#pragma once
// A/B mode (spec M7 §1 criterion 3, M7-D4, D5): the entry a JMP sends a listed replacement's calls to. On most calls
// it just runs the replacement. On a call the host says is due, it has the host run the original on the same state
// first (the host snapshots the game's globals, runs the original through xkrnl::call_guest_regs, keeps what it
// changed and puts the snapshot back), then runs the replacement and hands both results to the host, which compares
// them and stops the run at the first difference.
//
// The entry has the replacement's own signature, so the game calls it exactly as it called the original:
// Ab<&function>::entry for a function, and for a __thiscall method a __fastcall function whose first two parameters
// are ECX (this) and EDX (unused), which is how thiscall passes them.
//
// The same entries carry the stack scrub (spec M11-D8): with it on, every row goes through its entry, a row that is
// not replaced runs its original there, and after every call the host zeroes the guest stack below the call.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <cstring>
#include <type_traits>

#include "game/hybrid/call_regs.h"

namespace game {

// What the host provides (host/patch/ab_harness.cpp). `key` is the replacement's function address, which names its
// row of game::replacements().
struct AbServices {
    bool (*due)(const void* key);
    // Runs the original with these stack dwords and ECX/EDX, on the state as it is, and restores that state afterwards.
    xkrnl::GuestRegs (*run_original)(const void* key, const uint32_t* args, uint32_t count, xkrnl::GuestRegs in);
    // Compares the replacement's result and the state it left with the original's; a difference ends the run.
    void (*compare)(const void* key, const xkrnl::GuestRegs& original, const xkrnl::GuestRegs& replacement);
    // The stack scrub (spec M11-D8); null when it is off. Whether the row runs its original (it is not replaced); the
    // original's plain call (its bytes back for the call, nothing compared or restored); and what follows every call.
    bool (*runs_original)(const void* key) = nullptr;
    xkrnl::GuestRegs (*call_original)(const void* key, const uint32_t* args, uint32_t count,
                                      xkrnl::GuestRegs in) = nullptr;
    void (*after_call)(const void* key) = nullptr;
};
void set_ab_services(const AbServices* services);   // nullptr turns A/B off

namespace detail {

const AbServices* ab_services();
// True while an A/B comparison runs: the replaced functions it reaches take their plain path.
bool& ab_active();

// A member function's address as a plain pointer: what the patched JMP jumps to. On MSVC x86 a pointer to a member
// function of a class without virtual or multiple bases is a single code address.
template <typename M>
const void* member_address(M method) {
    static_assert(sizeof(M) == sizeof(void*), "only plain member functions can replace game code");
    const void* address;
    std::memcpy(&address, &method, sizeof address);
    return address;
}

// Runs one A/B comparison: the original through the host with `frame`'s parameters, then `replacement`, whose result
// is returned.
template <typename R, typename Call>
R compare_call(const void* key, CallFrame& frame, Call replacement) {
    const AbServices* s = ab_services();
    ab_active() = true;
    frame.in.float_return = std::is_floating_point_v<R> ? 1 : 0;
    const xkrnl::GuestRegs original = s->run_original(key, frame.stack, frame.count(), frame.in);
    if constexpr (std::is_void_v<R>) {
        replacement();
        ab_active() = false;
        s->compare(key, original, xkrnl::GuestRegs{});
    } else {
        const R result = replacement();
        ab_active() = false;
        s->compare(key, original, result_regs(result));
        return result;
    }
}

inline bool ab_due(const void* key) {
    const AbServices* s = ab_services();
    return s && !ab_active() && s->due(key);
}

// The stack scrub's two questions: does this row run its original, and the call that follows each row's.
inline bool runs_original(const void* key) {
    const AbServices* s = ab_services();
    return s && s->runs_original && s->runs_original(key);
}

template <typename R>
R original_call(const void* key, CallFrame& frame) {
    frame.in.float_return = std::is_floating_point_v<R> ? 1 : 0;
    if constexpr (std::is_void_v<R>) {
        ab_services()->call_original(key, frame.stack, frame.count(), frame.in);
    } else {
        return result_from<R>(ab_services()->call_original(key, frame.stack, frame.count(), frame.in));
    }
}

// Runs `call` (the row's original, its replacement, or a comparison of the two), then the host's after_call.
template <typename R, typename Call>
R then_after(const void* key, Call call) {
    const AbServices* s = ab_services();
    if constexpr (std::is_void_v<R>) {
        call();
        if (s && s->after_call) s->after_call(key);
    } else {
        const R result = call();
        if (s && s->after_call) s->after_call(key);
        return result;
    }
}

template <auto F>
struct Ab;

template <typename R, typename... A, R(__cdecl* F)(A...)>
struct Ab<F> {
    static R __cdecl entry(A... a) {
        const void* key = reinterpret_cast<const void*>(F);
        CallFrame frame;
        if (runs_original(key)) {
            (frame.stack_parameter<A>(a), ...);
            return then_after<R>(key, [&] { return original_call<R>(key, frame); });
        }
        if (!ab_due(key)) return then_after<R>(key, [&] { return F(a...); });
        (frame.stack_parameter<A>(a), ...);
        return then_after<R>(key, [&] { return compare_call<R>(key, frame, [&] { return F(a...); }); });
    }
};

template <typename R, typename... A, R(__stdcall* F)(A...)>
struct Ab<F> {
    static R __stdcall entry(A... a) {
        const void* key = reinterpret_cast<const void*>(F);
        CallFrame frame;
        if (runs_original(key)) {
            (frame.stack_parameter<A>(a), ...);
            return then_after<R>(key, [&] { return original_call<R>(key, frame); });
        }
        if (!ab_due(key)) return then_after<R>(key, [&] { return F(a...); });
        (frame.stack_parameter<A>(a), ...);
        return then_after<R>(key, [&] { return compare_call<R>(key, frame, [&] { return F(a...); }); });
    }
};

template <typename R, typename... A, R(__fastcall* F)(A...)>
struct Ab<F> {
    static R __fastcall entry(A... a) {
        const void* key = reinterpret_cast<const void*>(F);
        CallFrame frame;
        if (runs_original(key)) {
            (frame.fastcall_parameter<A>(a), ...);
            return then_after<R>(key, [&] { return original_call<R>(key, frame); });
        }
        if (!ab_due(key)) return then_after<R>(key, [&] { return F(a...); });
        (frame.fastcall_parameter<A>(a), ...);
        return then_after<R>(key, [&] { return compare_call<R>(key, frame, [&] { return F(a...); }); });
    }
};

// A method: thiscall passes `this` in ECX and the rest on the stack, as fastcall does with an unused EDX.
template <typename R, typename C, typename... A, R (__thiscall C::*M)(A...)>
struct Ab<M> {
    static R __fastcall entry(C* self, void*, A... a) {
        const void* key = member_address(M);
        CallFrame frame;
        frame.in.ecx = as_register(self);
        if (runs_original(key)) {
            (frame.stack_parameter<A>(a), ...);
            return then_after<R>(key, [&] { return original_call<R>(key, frame); });
        }
        if (!ab_due(key)) return then_after<R>(key, [&] { return (self->*M)(a...); });
        (frame.stack_parameter<A>(a), ...);
        return then_after<R>(key, [&] { return compare_call<R>(key, frame, [&] { return (self->*M)(a...); }); });
    }
};

}  // namespace detail
}  // namespace game
