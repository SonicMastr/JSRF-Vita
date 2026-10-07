#pragma once
// Convention bindings (spec M9-D3). A decompiled function in the portable core is a plain C++ function with no
// calling-convention keyword, because only MSVC x86 has them. On MSVC x86 a plain function is __cdecl and a member
// function is __thiscall, so originals with those conventions bind directly (JSRF_REPLACE, JSRF_REPLACE_METHOD). An
// original that is __fastcall (the first two integer or pointer parameters in ECX and EDX) or __stdcall (the callee
// pops its arguments) binds through an entry with that convention, which calls the core function:
//
//     JSRF_REPLACE_FASTCALL(0x001BA8F0, matrix::load, "A1044C26008B000F18000F184020F7")
//
// The JMP over the original and the A/B entry use Fastcall<&matrix::load>::entry; the row keeps the core function's
// name. The entry is a small thunk that calls the core function (they are in different libraries); it exists only on
// the hybrid host. A __thiscall original with stack arguments binds the same way, through Thiscall
// (JSRF_REPLACE_THISCALL, spec M12-D4).
#include <cstdint>

namespace game::detail {

template <auto F>
struct Fastcall;
template <typename R, typename... A, R (*F)(A...)>
struct Fastcall<F> {
    static R __fastcall entry(A... a) { return F(a...); }
};

template <auto F>
struct Stdcall;
template <typename R, typename... A, R (*F)(A...)>
struct Stdcall<F> {
    static R __stdcall entry(A... a) { return F(a...); }
};

// A __thiscall original (spec M12-D4), bound to a portable `R function(Self self, A... a)`. MSVC allows __thiscall
// only on member functions, so the entry is a __fastcall function with a dummy second parameter: ECX holds `self`,
// EDX is ignored (a thiscall caller leaves anything there), the rest are on the stack, and the callee pops them, which
// is thiscall's layout exactly.
template <auto F>
struct Thiscall;
template <typename R, typename Self, typename... A, R (*F)(Self, A...)>
struct Thiscall<F> {
    static R __fastcall entry(Self self, uint32_t /*unused_edx*/, A... a) { return F(self, a...); }
};

}  // namespace game::detail
