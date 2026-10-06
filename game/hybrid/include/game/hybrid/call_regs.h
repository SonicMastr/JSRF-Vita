#pragma once
// C++ values as an x86 call passes and returns them (spec M7-D3, D5): the dwords a parameter takes on the stack, the
// register a fastcall or thiscall parameter goes in, and the registers a result comes back in. ab.h and orig.h use
// these to hand a call to xkrnl::call_guest_regs and to read what it returned.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>

namespace game::detail {

// How many dwords a parameter of type T takes on the x86 stack (or in ECX/EDX). MSVC passes a reference as a pointer.
template <typename T>
constexpr uint32_t dwords() {
    if constexpr (std::is_reference_v<T>) return 1;
    else return uint32_t((sizeof(T) + 3) / 4);
}

// Whether MSVC passes a fastcall parameter of declared type P in a register, while one of ECX and EDX is free: an
// integer, enum, pointer or reference of a dword or less. A float or a structure goes on the stack and takes no
// register (clang's MSVC-compatible X86_32ABIInfo, shouldPrimitiveUseInReg and shouldAggregateUseDirect, encodes the
// same rule; tests/game_hybrid/test_orig.cpp checks it against MSVC).
template <typename P>
constexpr bool fastcall_register_type() {
    using D = std::remove_cv_t<std::remove_reference_t<P>>;
    constexpr bool integer_like = std::is_integral_v<D> || std::is_enum_v<D> || std::is_pointer_v<D>;
    return std::is_reference_v<P> || (integer_like && sizeof(D) <= 4);
}

// The stack dwords of a fastcall function's parameters A...: those after the first two that take a register, and
// every one that takes none.
template <typename... A>
constexpr uint32_t fastcall_stack_dwords() {
    uint32_t stack = 0;
    int registers = 0;
    ((fastcall_register_type<A>() && registers < 2 ? void(++registers) : void(stack += dwords<A>())), ...);
    return stack;
}

// Appends `value`'s dwords (a parameter as the x86 stack holds it).
template <typename T>
void push_dwords(uint32_t*& out, const T& value) {
    uint32_t words[(sizeof(T) + 3) / 4] = {};
    std::memcpy(words, &value, sizeof(T));
    for (uint32_t w : words) *out++ = w;
}

// A dword-or-smaller parameter as the register value fastcall or thiscall passes.
template <typename T>
uint32_t as_register(const T& value) {
    static_assert(sizeof(T) <= 4, "register parameters are at most a dword");
    uint32_t r = 0;
    std::memcpy(&r, &value, sizeof(T));
    return r;
}

// A call's parameters laid out as xkrnl::call_guest_regs takes them: the stack dwords, first parameter at the lowest
// address, and ECX/EDX.
struct CallFrame {
    static constexpr uint32_t kCapacity = 64;   // stack dwords; callers static_assert their parameters fit
    uint32_t stack[kCapacity] = {};
    uint32_t* end = stack;
    xkrnl::GuestRegs in;
    int registers_used = 0;   // fastcall's ECX, then EDX

    uint32_t count() const { return uint32_t(end - stack); }

    // A parameter of declared type P that goes on the stack (every cdecl, stdcall and thiscall parameter after
    // `this`). P is given explicitly so a reference is seen as one: MSVC passes it as the address of its object.
    template <typename P>
    void stack_parameter(const std::remove_reference_t<P>& value) {
        if constexpr (std::is_reference_v<P>) push_dwords(end, std::addressof(value));
        else push_dwords(end, value);
    }

    // A fastcall parameter of declared type P. MSVC passes the first two that fastcall_register_type accepts, left
    // to right, in ECX and EDX; the rest go on the stack.
    template <typename P>
    void fastcall_parameter(const std::remove_reference_t<P>& value) {
        if constexpr (fastcall_register_type<P>()) {
            if (registers_used < 2) {
                uint32_t& r = registers_used++ == 0 ? in.ecx : in.edx;
                if constexpr (std::is_reference_v<P>) r = as_register(std::addressof(value));
                else r = as_register(value);
                return;
            }
        }
        stack_parameter<P>(value);
    }
};

// Whether parameters of types A... fit a CallFrame.
template <typename... A>
constexpr bool fits_call_frame() {
    return (0 + ... + dwords<A>()) <= CallFrame::kCapacity;
}

// The registers a C++ result is returned in: ST0 for a floating-point one, EAX (and EDX for 64 bits) otherwise.
template <typename R>
xkrnl::GuestRegs result_regs(const R& r) {
    xkrnl::GuestRegs regs;
    if constexpr (std::is_floating_point_v<R>) {
        regs.st0 = double(r);
    } else {
        uint32_t words[2] = {};
        std::memcpy(words, &r, sizeof(R) < 8 ? sizeof(R) : 8);
        regs.eax = words[0];
        regs.edx = words[1];
    }
    return regs;
}

// The inverse: the C++ result a call returned in `regs`. A float result is rounded from ST0's value, as the caller
// stores it.
template <typename R>
R result_from(const xkrnl::GuestRegs& regs) {
    if constexpr (std::is_void_v<R>) {
        return;
    } else if constexpr (std::is_floating_point_v<R>) {
        return R(regs.st0);
    } else {
        static_assert(sizeof(R) <= 8, "results come back in EAX or EDX:EAX");
        const uint32_t words[2] = {regs.eax, regs.edx};
        R r;
        std::memcpy(&r, words, sizeof(R));
        return r;
    }
}

}  // namespace game::detail
