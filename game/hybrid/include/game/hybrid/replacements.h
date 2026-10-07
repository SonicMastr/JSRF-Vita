#pragma once
// Decompiled game functions that replace the originals (spec M7-D2, D3, umbrella §6.4). Each is a row of
// game::replacements(): the original's address, the C++ function, and the original's first bytes, which the host
// checks before it patches a JMP over them. The calling convention, the return kind and the argument size come from
// the function's own type, so a row cannot disagree with its function.
//
// MSVC x86 spells the conventions in the function type (__cdecl, __stdcall, __thiscall, __fastcall), which is what the
// templates below read. The hybrid layer is built for x86 only (game/hybrid/CMakeLists.txt); the portable functions
// it binds have no convention keyword (game/hybrid/bindings.h, spec M9-D3).
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "game/hybrid/ab.h"
#include "game/hybrid/bindings.h"

namespace game {

enum class Convention { Cdecl, Stdcall, Thiscall, Fastcall };

// Where a function leaves its result: nowhere, EAX, EDX:EAX (64-bit), or ST0 (a float or a double).
enum class Returns { Nothing, Eax, EaxEdx, Float, Double };

// A/B footprints (spec M9-D7): the memory a call writes outside the game globals (the snapshot A/B always takes), as
// regions of guest memory computed from the call's arguments before the original runs. A/B snapshots, compares and
// restores them together with the globals, so a function that writes through a pointer can be compared without its
// original's write being applied twice.
struct FootprintCall {
    uint32_t ecx = 0;                  // fastcall's first parameter, or thiscall's `this`
    uint32_t edx = 0;                  // fastcall's second parameter
    const uint32_t* stack = nullptr;   // the stack argument dwords, the first argument first
    uint32_t stack_count = 0;
};
struct Footprint {
    struct Region {
        uint32_t address = 0;   // guest address
        uint32_t size = 0;
    };
    static constexpr uint32_t kMaxRegions = 8;
    Region regions[kMaxRegions];
    uint32_t count = 0;
    bool overflowed = false;   // more regions were added than fit; A/B stops the run
    void add(uint32_t address, uint32_t size) {
        if (count < kMaxRegions) regions[count++] = Region{address, size};
        else overflowed = true;
    }
};
using FootprintFunction = void (*)(const FootprintCall& call, Footprint& out);

struct Replacement {
    uint32_t address = 0;          // the original's entry
    const char* name = "";         // the C++ function's name, which --replacements files and logs use
    const char* bytes = "";        // the original's first bytes in hex: at least the 5 a JMP rel32 overwrites
    const void* function = nullptr;
    const void* ab_entry = nullptr;   // the A/B entry with the same signature (game/hybrid/ab.h): the JMP's target under --ab
    Convention convention = Convention::Cdecl;
    Returns returns = Returns::Nothing;
    uint32_t result_bytes = 0;     // sizeof the result (0 for void): A/B compares only these bytes of EAX/EDX
    uint32_t arg_dwords = 0;       // argument dwords, counting this (thiscall) and ECX/EDX (fastcall)
    uint32_t stack_dwords = 0;     // the argument dwords on the stack: what the register-keeping entry copies (M12-D13)
    bool takes_pointers = false;   // a pointer or reference parameter, or `this`: writes A/B would not compare (M7-D5)
    bool planted = false;          // a deliberately wrong replacement for the harness's own test; never on by default
    FootprintFunction footprint = nullptr;   // what a call writes outside the game globals (M9-D7); null: nothing known
    // Why A/B cannot compare this row, or null (spec M11-D3): lockstep's hash compare checks it instead.
    const char* lockstep_only_reason = nullptr;
};

// `row` with a footprint: game::with_footprint(JSRF_REPLACE_FASTCALL(...), footprint_function).
inline Replacement with_footprint(Replacement row, FootprintFunction footprint) {
    row.footprint = footprint;
    return row;
}

// `row` checked by lockstep only (spec M11-D3): A/B runs the original first and then restores a snapshot of memory, which
// cannot undo what a call does in the kernel (an allocator's reservations and commits), so the second run would see a
// different kernel. --ab refuses such a row with `reason`; integration_diff's hash compare checks it.
inline Replacement lockstep_only(Replacement row, const char* reason) {
    row.lockstep_only_reason = reason;
    return row;
}

// Every replacement, real and planted, in table order (game/hybrid/src/replacements.cpp).
const std::vector<Replacement>& replacements();

// One area's rows within replacements() (spec M12-D9): its name, the index of its first row and its number of rows.
struct ReplacementArea {
    const char* name;
    size_t first;
    size_t count;
};
// The areas, in table order (game/hybrid/src/rows/).
const std::vector<ReplacementArea>& replacement_areas();
// The row named `name`, or nullptr.
const Replacement* find_replacement(const char* name);

namespace detail {

// A parameter through which the function can write memory the A/B snapshot does not cover (spec M7-D5).
template <typename T>
constexpr bool is_pointer_like() {
    return std::is_pointer_v<std::remove_reference_t<T>> || std::is_reference_v<T>;
}

// The result kinds the harness supports: MSVC x86 returns these in EAX, EDX:EAX or ST0. A class result goes through a
// hidden pointer, which neither the A/B entries nor game::orig model.
template <typename R>
constexpr Returns returns_of() {
    static_assert(std::is_void_v<R> || std::is_arithmetic_v<R> || std::is_enum_v<R> || std::is_pointer_v<R>,
                  "a replacement returns void, a number, an enum or a pointer");
    if constexpr (std::is_void_v<R>) return Returns::Nothing;
    else if constexpr (std::is_floating_point_v<R> && sizeof(R) == 4) return Returns::Float;
    else if constexpr (std::is_floating_point_v<R>) return Returns::Double;   // double and long double: 8 bytes on MSVC
    else if constexpr (sizeof(R) == 8) return Returns::EaxEdx;
    else return Returns::Eax;
}

template <typename R>
constexpr uint32_t result_bytes() {
    if constexpr (std::is_void_v<R>) return 0;
    else return uint32_t(sizeof(R));
}

// The convention, return kind and argument dwords of a function pointer type.
template <typename F>
struct Signature;
template <typename R, typename... A>
struct Signature<R(__cdecl*)(A...)> {
    static constexpr Convention convention = Convention::Cdecl;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t result = result_bytes<R>();
    static constexpr uint32_t arg_dwords = (0 + ... + dwords<A>());
    static constexpr uint32_t stack_dwords = arg_dwords;
    static constexpr bool takes_pointers = (false || ... || is_pointer_like<A>());
};
template <typename R, typename... A>
struct Signature<R(__stdcall*)(A...)> {
    static constexpr Convention convention = Convention::Stdcall;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t result = result_bytes<R>();
    static constexpr uint32_t arg_dwords = (0 + ... + dwords<A>());
    static constexpr uint32_t stack_dwords = arg_dwords;
    static constexpr bool takes_pointers = (false || ... || is_pointer_like<A>());
};
template <typename R, typename... A>
struct Signature<R(__fastcall*)(A...)> {
    static constexpr Convention convention = Convention::Fastcall;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t result = result_bytes<R>();
    static constexpr uint32_t arg_dwords = (0 + ... + dwords<A>());
    static constexpr uint32_t stack_dwords = fastcall_stack_dwords<A...>();
    static constexpr bool takes_pointers = (false || ... || is_pointer_like<A>());
};
template <typename R, typename C, typename... A>
struct Signature<R (__thiscall C::*)(A...)> {
    static constexpr Convention convention = Convention::Thiscall;
    static constexpr Returns returns = returns_of<R>();
    static constexpr uint32_t result = result_bytes<R>();
    static constexpr uint32_t arg_dwords = 1 + (0 + ... + dwords<A>());   // this, in ECX
    static constexpr uint32_t stack_dwords = (0 + ... + dwords<A>());
    static constexpr bool takes_pointers = true;                          // this
};

// The guest-entry stub copies this many argument dwords to the host stack in deterministic mode (kArgDwords,
// libs/xkrnl/src/x86/stack_switch.cpp), which bounds a replacement's stack arguments.
constexpr uint32_t kMaxArgDwords = 32;

template <typename F>
Replacement make(uint32_t address, const char* name, const char* bytes, const void* function, const void* ab_entry,
                 bool planted) {
    static_assert(Signature<F>::arg_dwords <= kMaxArgDwords, "more argument dwords than the guest-entry stub copies");
    Replacement r;
    r.address = address;
    r.name = name;
    r.bytes = bytes;
    r.function = function;
    r.ab_entry = ab_entry;
    r.convention = Signature<F>::convention;
    r.returns = Signature<F>::returns;
    r.result_bytes = Signature<F>::result;
    r.arg_dwords = Signature<F>::arg_dwords;
    r.stack_dwords = Signature<F>::stack_dwords;
    r.takes_pointers = Signature<F>::takes_pointers;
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
// The same, by the name the override lists (game/overrides/<area>.inc) give a cdecl original.
#define JSRF_REPLACE_CDECL(address, function, bytes) JSRF_REPLACE(address, function, bytes)
// The same for a member function (__thiscall) of `Class`, named "Class::method".
#define JSRF_REPLACE_METHOD(address, Class, method, bytes)                                    \
    ::game::detail::make<decltype(&Class::method)>(                                           \
        address, #Class "::" #method, bytes, ::game::detail::member_address(&Class::method),  \
        reinterpret_cast<const void*>(&::game::detail::Ab<&Class::method>::entry), false)
// A portable function (no convention keyword) standing in for a __fastcall or __stdcall original (spec M9-D3): the JMP
// goes to a binding entry with that convention, which calls `function`; the row keeps `function`'s name.
#define JSRF_REPLACE_FASTCALL(address, function, bytes)                                       \
    JSRF_REPLACE_BOUND(address, function, ::game::detail::Fastcall<&function>::entry, bytes)
#define JSRF_REPLACE_STDCALL(address, function, bytes)                                        \
    JSRF_REPLACE_BOUND(address, function, ::game::detail::Stdcall<&function>::entry, bytes)
// A portable `R function(Self self, A... a)` standing in for a __thiscall original (spec M12-D4).
#define JSRF_REPLACE_THISCALL(address, function, bytes)                                       \
    JSRF_REPLACE_BOUND(address, function, ::game::detail::Thiscall<&function>::entry, bytes)
#define JSRF_REPLACE_BOUND(address, function, binding, bytes)                                 \
    ::game::detail::make<decltype(&binding)>(                                                 \
        address, #function, bytes, reinterpret_cast<const void*>(&binding),                   \
        reinterpret_cast<const void*>(&::game::detail::Ab<&binding>::entry), false)
// A deliberately wrong replacement for the harness's own test (spec M7 §1 criterion 5).
#define JSRF_REPLACE_PLANTED(address, function, bytes)                                        \
    ::game::detail::make<decltype(&function)>(                                                \
        address, #function, bytes, reinterpret_cast<const void*>(&function),                  \
        reinterpret_cast<const void*>(&::game::detail::Ab<&function>::entry), true)
