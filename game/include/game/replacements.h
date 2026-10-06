#pragma once
// Decompiled game functions that replace the originals (spec M7-D2, D3, umbrella §6.4). Each is a row of
// game::replacements(): the original's address, the C++ function, and the original's first bytes, which the host
// checks before it patches a JMP over them. The calling convention, the return kind and the argument size come from
// the function's own type, so a row cannot disagree with its function.
//
// MSVC x86 spells the conventions in the function type (__cdecl, __stdcall, __thiscall, __fastcall), which is what the
// templates below read. The game library is built for x86 only (game/CMakeLists.txt).
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "game/ab.h"

namespace game {

enum class Convention { Cdecl, Stdcall, Thiscall, Fastcall };

// Where a function leaves its result: nowhere, EAX, EDX:EAX (64-bit), or ST0 (a float or a double).
enum class Returns { Nothing, Eax, EaxEdx, Float, Double };

struct Replacement {
    uint32_t address = 0;          // the original's entry
    const char* name = "";         // the C++ function's name, which --replacements files and logs use
    const char* bytes = "";        // the original's first bytes in hex: at least the 5 a JMP rel32 overwrites
    const void* function = nullptr;
    const void* ab_entry = nullptr;   // the A/B entry with the same signature (game/ab.h): the JMP's target under --ab
    Convention convention = Convention::Cdecl;
    Returns returns = Returns::Nothing;
    uint32_t arg_dwords = 0;       // argument dwords, counting this (thiscall) and ECX/EDX (fastcall)
    bool planted = false;          // a deliberately wrong replacement for the harness's own test; never on by default
};

// Every replacement, real and planted, in table order (game/src/replacements.cpp).
const std::vector<Replacement>& replacements();
// The row named `name`, or nullptr.
const Replacement* find_replacement(const char* name);

namespace detail {

// How many dwords a parameter of type T takes on the x86 stack (or in ECX/EDX).
template <typename T>
constexpr uint32_t dwords() {
    return uint32_t((sizeof(T) + 3) / 4);
}

template <typename R>
constexpr Returns returns_of() {
    if constexpr (std::is_void_v<R>) return Returns::Nothing;
    else if constexpr (std::is_same_v<R, float>) return Returns::Float;
    else if constexpr (std::is_same_v<R, double>) return Returns::Double;
    else if constexpr (sizeof(R) == 8) return Returns::EaxEdx;
    else return Returns::Eax;
}

// The convention, return kind and argument dwords of a function pointer type.
template <typename F>
struct Signature;
template <typename R, typename... A>
struct Signature<R(__cdecl*)(A...)> {
    static constexpr Convention convention = Convention::Cdecl;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t arg_dwords = (0 + ... + dwords<A>());
};
template <typename R, typename... A>
struct Signature<R(__stdcall*)(A...)> {
    static constexpr Convention convention = Convention::Stdcall;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t arg_dwords = (0 + ... + dwords<A>());
};
template <typename R, typename... A>
struct Signature<R(__fastcall*)(A...)> {
    static constexpr Convention convention = Convention::Fastcall;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t arg_dwords = (0 + ... + dwords<A>());
};
template <typename R, typename C, typename... A>
struct Signature<R (__thiscall C::*)(A...)> {
    static constexpr Convention convention = Convention::Thiscall;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t arg_dwords = 1 + (0 + ... + dwords<A>());   // this, in ECX
};

template <typename F>
Replacement make(uint32_t address, const char* name, const char* bytes, const void* function, const void* ab_entry,
                 bool planted) {
    Replacement r;
    r.address = address;
    r.name = name;
    r.bytes = bytes;
    r.function = function;
    r.ab_entry = ab_entry;
    r.convention = Signature<F>::convention;
    r.returns = Signature<F>::returns;
    r.arg_dwords = Signature<F>::arg_dwords;
    r.planted = planted;
    return r;
}

}  // namespace detail
}  // namespace game

// A row of game::replacements(): the original at `address`, whose first bytes are `bytes`, is replaced by `function`.
#define JSRF_REPLACE(address, function, bytes)                                                \
    ::game::detail::make<decltype(&function)>(                                                \
        address, #function, bytes, reinterpret_cast<const void*>(&function),                  \
        reinterpret_cast<const void*>(&::game::detail::Ab<&function>::entry), false)
// The same for a member function (__thiscall) of `Class`.
#define JSRF_REPLACE_METHOD(address, Class, method, bytes)                                    \
    ::game::detail::make<decltype(&Class::method)>(                                           \
        address, #method, bytes, ::game::detail::member_address(&Class::method),              \
        reinterpret_cast<const void*>(&::game::detail::Ab<&Class::method>::entry), false)
// A deliberately wrong replacement for the harness's own test (spec M7 §1 criterion 5).
#define JSRF_REPLACE_PLANTED(address, function, bytes)                                        \
    ::game::detail::make<decltype(&function)>(                                                \
        address, #function, bytes, reinterpret_cast<const void*>(&function),                  \
        reinterpret_cast<const void*>(&::game::detail::Ab<&function>::entry), true)
