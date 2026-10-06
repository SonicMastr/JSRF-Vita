#pragma once
// Calling game code from a replacement (spec M7 §1 criterion 1): game::orig<F>(address)(arguments...) calls the
// function at `address` (a callee not yet decompiled) with the convention F names, through xkrnl::call_guest_regs.
// In deterministic mode a replacement runs on the host stack (it is reached through a guest-entry stub, M4b-D13), and
// call_guest_regs moves the call to the guest stack; elsewhere it calls in place. The image is mapped at its own
// addresses (spec §3.2), so `address` is the code's address in this process.
//
//     const int sum = game::orig<int(__cdecl*)(int, int)>(0x0012A3B0)(1, 2);
//     game::orig<void(__thiscall*)(Object*, int)>(0x0012A400)(object, 5);   // `this` first
#include <xkrnl/kernel.h>

#include <cstdint>
#include <type_traits>

#include "game/hybrid/call_regs.h"

namespace game {

namespace detail {

template <typename R>
R call_original(uint32_t address, CallFrame& frame) {
    frame.in.float_return = std::is_floating_point_v<R> ? 1 : 0;
    const xkrnl::GuestRegs out =
        xkrnl::call_guest_regs(reinterpret_cast<const void*>(uintptr_t(address)), frame.stack, frame.count(), frame.in);
    return result_from<R>(out);
}

}  // namespace detail

template <typename F>
struct Orig;
// Every specialisation below static_asserts that its parameters fit a CallFrame.

template <typename R, typename... A>
struct Orig<R(__cdecl*)(A...)> {
    static_assert(detail::fits_call_frame<A...>(), "more parameter dwords than a CallFrame holds");
    uint32_t address;
    R operator()(A... a) const {
        detail::CallFrame frame;
        (frame.stack_parameter<A>(a), ...);
        return detail::call_original<R>(address, frame);
    }
};

template <typename R, typename... A>
struct Orig<R(__stdcall*)(A...)> {
    static_assert(detail::fits_call_frame<A...>(), "more parameter dwords than a CallFrame holds");
    uint32_t address;
    R operator()(A... a) const {
        detail::CallFrame frame;
        (frame.stack_parameter<A>(a), ...);
        return detail::call_original<R>(address, frame);
    }
};

template <typename R, typename... A>
struct Orig<R(__fastcall*)(A...)> {
    static_assert(detail::fits_call_frame<A...>(), "more parameter dwords than a CallFrame holds");
    uint32_t address;
    R operator()(A... a) const {
        detail::CallFrame frame;
        (frame.fastcall_parameter<A>(a), ...);
        return detail::call_original<R>(address, frame);
    }
};

// A method of game code: `this` (the first parameter of F, which is written as a plain function type because C++
// has no pointer to a member function at an address) goes in ECX, the rest on the stack.
template <typename R, typename C, typename... A>
struct Orig<R(__thiscall*)(C*, A...)> {
    static_assert(detail::fits_call_frame<A...>(), "more parameter dwords than a CallFrame holds");
    uint32_t address;
    R operator()(C* self, A... a) const {
        detail::CallFrame frame;
        frame.in.ecx = detail::as_register(self);
        (frame.stack_parameter<A>(a), ...);
        return detail::call_original<R>(address, frame);
    }
};

template <typename F>
Orig<F> orig(uint32_t address) {
    return Orig<F>{address};
}

}  // namespace game
