#pragma once
// C++ values as an x86 call passes and returns them (spec M7-D3, D5): the dwords a parameter takes on the stack, the
// register a fastcall or thiscall parameter goes in, and the registers a result comes back in. ab.h and orig.h use
// these to hand a call to xkrnl::call_guest_regs and to read what it returned.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <cstring>
#include <type_traits>

namespace game::detail {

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
    uint32_t stack[64] = {};
    uint32_t* end = stack;
    xkrnl::GuestRegs in;
    int registers_used = 0;   // fastcall's ECX, then EDX

    uint32_t count() const { return uint32_t(end - stack); }

    // A parameter that goes on the stack (every cdecl, stdcall and thiscall parameter after `this`).
    template <typename T>
    void stack_parameter(const T& value) {
        push_dwords(end, value);
    }

    // A fastcall parameter. MSVC passes the first two dword-or-smaller parameters, left to right, in ECX and EDX, and
    // the rest on the stack.
    template <typename T>
    void fastcall_parameter(const T& value) {
        if constexpr (sizeof(T) <= 4) {
            if (registers_used < 2) {
                (registers_used++ == 0 ? in.ecx : in.edx) = as_register(value);
                return;
            }
        }
        push_dwords(end, value);
    }
};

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
