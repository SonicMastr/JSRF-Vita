#pragma once
// Adapters (spec M14-D7): how translated game code calls a kernel export or an XDK replacement on a host that is not
// 32-bit x86. Translated code keeps the x86 registers in a game::recomp::Cpu and its stack in guest memory; a host
// function takes C++ parameters. adapt<&Function, Convention> reads the function's parameters from the registers and
// the guest stack the way the original's callers pass them, calls it, writes its result where the callers read it,
// and pops the stack as the convention does.
//
// The adapter comes from the C++ signature, so nothing is generated or written twice. Each parameter is read as
// dwords, the x86 ABI's unit (MSVC x86 passes every argument of 4 bytes or fewer in one stack dword, an 8-byte one in
// two, low dword first):
//   - xmem::GuestPtr<T>: the guest address, one dword (GuestPtr::at);
//   - integers, enums and 4-byte structures: one dword, truncated to the parameter's size (a BOOLEAN or a KIRQL
//     arrives in a whole dword, of which the callee reads the low byte);
//   - float: one dword, its bits; double, 64-bit integers and 8-byte structures (LARGE_INTEGER): two dwords;
//   - a host pointer T* or reference T& (decompiled game code takes them, spec M9-D3): one dword, the guest address,
//     converted with xmem::host; guest address 0 is nullptr.
// Results:
//   - void: nothing (EAX is left as it was; no caller reads it);
//   - 4 bytes or fewer: EAX, zero- or sign-extended from the type; a host pointer as its guest address (nullptr: 0);
//   - 64-bit integers: EDX:EAX;
//   - float and double: the x87's ST0 (`st0`, with `returns_float` set), as the translation of an FSTP after the call
//     reads it (game/recomp/cpu.h, spec M13-D5).
// Conventions (the XDK's, spec M2 §3.3): stdcall pops its stack arguments, cdecl leaves them to the caller, and
// fastcall takes the first two integers, enums, pointers or references of 4 bytes or fewer, in order, in ECX and EDX,
// the rest on the stack, which it pops (MSVC's rule, game/hybrid/call_regs.h fastcall_register_type: a float, a
// structure such as GuestPtr, or a larger value goes on the stack and does not use up a register); thiscall takes
// `this` in ECX and the rest on the stack, which it pops.
// Every adapter also pops the return address the translated CALL pushed (JSRF_RC_CALL_EXTERNAL, tools/recomp). The
// adapter only reads ECX and EDX; what the caller finds in them afterwards is the native host's choice
// (host_native/runtime/overrides.cpp, as the hybrid host's entries leave them, spec M14-D10).
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>

#include <xmem/guest.h>

#include "xkrnl/callconv.h"
#include "xkrnl/exports.h"

namespace xkrnl {

// The registers a call between translated code and a host function crosses: the part of game::recomp::Cpu an
// adapter reads and writes. The native host copies these in and out around the call (xkrnl may not depend on game/).
struct GuestFrame {
    uint32_t eax = 0, ecx = 0, edx = 0, esp = 0;
    double st0 = 0;             // a float or double result
    uint32_t returns_float = 0; // set with st0
};

// An adapter, as a registration row holds it.
using NativeEntry = void (*)(GuestFrame&);

namespace adapter_detail {

template <typename T>
struct IsGuestPtr : std::false_type {};
template <typename T>
struct IsGuestPtr<xmem::GuestPtr<T>> : std::true_type {};

template <typename T>
constexpr uint32_t dwords_of() {
    if constexpr (std::is_reference_v<T> || std::is_pointer_v<T>) {
        return 1;   // a guest address
    } else {
        static_assert(sizeof(T) <= 8, "an x86 argument of more than 8 bytes is not passed by value in the XDK");
        return sizeof(T) > 4 ? 2 : 1;
    }
}

inline uint32_t stack_dword(const GuestFrame& f, uint32_t offset) {
    uint32_t v;
    // +4 skips the return address at ESP.
    std::memcpy(&v, xmem::host<uint8_t>(f.esp + 4 + offset), 4);
    return v;
}

// A parameter from its dwords (`high` is used only by 8-byte types).
template <typename T>
T from_dwords(uint32_t low, uint32_t high) {
    using U = std::remove_cv_t<T>;
    if constexpr (std::is_reference_v<T>) {
        static_assert(!std::is_pointer_v<std::remove_cv_t<std::remove_reference_t<T>>>,
                      "a reference to a pointer would read a 4-byte guest slot as a host pointer");
        return *xmem::host<std::remove_reference_t<T>>(low);
    } else if constexpr (std::is_pointer_v<U>) {
        static_assert(!std::is_pointer_v<std::remove_cv_t<std::remove_pointer_t<U>>>,
                      "a pointer to a pointer would read a 4-byte guest slot as a host pointer");
        return low == 0 ? nullptr : xmem::host<std::remove_pointer_t<U>>(low);
    } else if constexpr (IsGuestPtr<U>::value) {
        return U::at(low);
    } else if constexpr (std::is_same_v<U, bool>) {
        return (low & 0xFF) != 0;   // a C++ bool parameter: the low byte, as MSVC's callee reads it
    } else if constexpr (sizeof(U) == 8) {
        const uint64_t bits = uint64_t(low) | (uint64_t(high) << 32);
        U value;
        std::memcpy(&value, &bits, 8);
        return value;
    } else if constexpr (std::is_integral_v<U> || std::is_enum_v<U>) {
        return static_cast<U>(low);
    } else {
        static_assert(std::is_trivially_copyable_v<U>, "a by-value parameter must be plain data");
        U value;
        std::memcpy(&value, &low, sizeof(U));   // float, or a structure of 4 bytes or fewer: the low bytes
        return value;
    }
}

// Where each parameter is: register 0 (ECX), 1 (EDX), or the stack at a byte offset from the first argument.
struct Slot {
    int reg = -1;
    uint32_t offset = 0;
};

// Whether MSVC passes a parameter of declared type P in ECX or EDX while one is free: an integer, enum, pointer or
// reference of a dword or less (game/hybrid/call_regs.h fastcall_register_type, its twin, which
// tests/game_hybrid/test_orig.cpp checks against MSVC). A float or a structure goes on the stack and takes none. A
// pointer or reference is a 4-byte guest address whatever the host's pointer size, so its own size does not count.
template <typename P>
constexpr bool register_type() {
    using D = std::remove_cv_t<std::remove_reference_t<P>>;
    if constexpr (std::is_reference_v<P> || std::is_pointer_v<D>)
        return true;
    else
        return (std::is_integral_v<D> || std::is_enum_v<D>) && sizeof(D) <= 4;
}

template <CallConv C, typename... A>
struct Layout {
    static constexpr size_t kCount = sizeof...(A);
    static constexpr std::array<uint32_t, kCount == 0 ? 1 : kCount> kDwords = {dwords_of<A>()...};
    static constexpr std::array<bool, kCount == 0 ? 1 : kCount> kRegister = {register_type<A>()...};

    static constexpr std::array<Slot, kCount == 0 ? 1 : kCount> slots() {
        std::array<Slot, kCount == 0 ? 1 : kCount> s{};
        // The registers the convention passes small parameters in: ECX and EDX (fastcall), ECX (thiscall), none.
        const int registers = C == CallConv::Fastcall ? 2 : C == CallConv::Thiscall ? 1 : 0;
        int next_reg = 0;
        uint32_t offset = 0;
        for (size_t i = 0; i < kCount; ++i) {
            if (next_reg < registers && kRegister[i]) {
                s[i].reg = next_reg++;
            } else {
                s[i].offset = offset;
                offset += 4 * kDwords[i];
            }
        }
        return s;
    }
    static constexpr uint32_t stack_size() {
        uint32_t bytes = 0;
        const auto s = slots();
        for (size_t i = 0; i < kCount; ++i) bytes += s[i].reg < 0 ? 4 * kDwords[i] : 0;
        return bytes;
    }
};

template <CallConv C, size_t I, typename... A>
decltype(auto) argument(const GuestFrame& f) {
    using T = std::tuple_element_t<I, std::tuple<A...>>;
    constexpr Slot slot = Layout<C, A...>::slots()[I];
    if constexpr (slot.reg == 0) {
        return from_dwords<T>(f.ecx, 0);
    } else if constexpr (slot.reg == 1) {
        return from_dwords<T>(f.edx, 0);
    } else if constexpr (dwords_of<T>() == 2) {
        return from_dwords<T>(stack_dword(f, slot.offset), stack_dword(f, slot.offset + 4));
    } else {
        return from_dwords<T>(stack_dword(f, slot.offset), 0);
    }
}

// Whether a result is extended with its sign: a signed integer, or an enum whose underlying type is one.
template <typename U>
constexpr bool is_signed_value() {
    if constexpr (std::is_enum_v<U>)
        return std::is_signed_v<std::underlying_type_t<U>>;
    else
        return std::is_signed_v<U>;
}

template <typename R>
void store_result(GuestFrame& f, R r) {
    using U = std::remove_cv_t<R>;
    if constexpr (std::is_pointer_v<U>) {
        f.eax = r == nullptr ? 0u : uint32_t(xmem::guest(r));
    } else if constexpr (std::is_floating_point_v<U>) {
        f.st0 = double(r);
        f.returns_float = 1;
    } else if constexpr (sizeof(U) == 8) {
        uint64_t bits;
        std::memcpy(&bits, &r, 8);
        f.eax = uint32_t(bits);
        f.edx = uint32_t(bits >> 32);
    } else if constexpr (std::is_integral_v<U> || std::is_enum_v<U>) {
        // Zero- or sign-extended from the type's width (MOVZX/MOVSX), so a caller reading all of EAX sees the value.
        if constexpr (is_signed_value<U>())
            f.eax = uint32_t(int32_t(r));
        else
            f.eax = uint32_t(r);
    } else {
        static_assert(std::is_trivially_copyable_v<U> && sizeof(U) <= 4, "a result in EAX must be 4 bytes or fewer");
        uint32_t bits = 0;
        std::memcpy(&bits, &r, sizeof(U));
        f.eax = bits;
    }
}

template <CallConv C, typename R, typename... A, size_t... I>
void invoke(R (*fn)(A...), GuestFrame& f, std::index_sequence<I...>) {
    if constexpr (C == CallConv::Thiscall) {
        static_assert(sizeof...(A) > 0 && Layout<C, A...>::kRegister[0], "a thiscall's first parameter is `this`, in ECX");
    }
    if constexpr (std::is_void_v<R>) {
        fn(argument<C, I, A...>(f)...);
    } else {
        store_result<R>(f, fn(argument<C, I, A...>(f)...));
    }
    // The return address always; the arguments too unless the caller cleans them up (cdecl).
    f.esp += 4 + (C == CallConv::Cdecl ? 0 : Layout<C, A...>::stack_size());
}

// One adapter per function: Adapter<F, C>::call. On 32-bit x86 the convention keyword is part of the function's type,
// so each convention has its own specialization (and must agree with C); elsewhere every function has the same type
// and C alone decides.
template <auto F, CallConv C>
struct Adapter;

#if defined(_M_IX86)
template <typename R, typename... A, R(__stdcall* F)(A...), CallConv C>
struct Adapter<F, C> {
    static_assert(C == CallConv::Stdcall, "a __stdcall function registered with another convention");
    static R plain(A... a) { return F(a...); }
    static void call(GuestFrame& f) { invoke<C>(&plain, f, std::index_sequence_for<A...>{}); }
};
template <typename R, typename... A, R(__fastcall* F)(A...), CallConv C>
struct Adapter<F, C> {
    static_assert(C == CallConv::Fastcall, "a __fastcall function registered with another convention");
    static R plain(A... a) { return F(a...); }
    static void call(GuestFrame& f) { invoke<C>(&plain, f, std::index_sequence_for<A...>{}); }
};
template <typename R, typename... A, R(__cdecl* F)(A...), CallConv C>
struct Adapter<F, C> {
    static_assert(C == CallConv::Cdecl, "a __cdecl function registered with another convention");
    static void call(GuestFrame& f) { invoke<C>(F, f, std::index_sequence_for<A...>{}); }
};
#else
template <typename R, typename... A, R (*F)(A...), CallConv C>
struct Adapter<F, C> {
    static_assert(C != CallConv::None, "an adapter needs the function's convention");
    static void call(GuestFrame& f) { invoke<C>(F, f, std::index_sequence_for<A...>{}); }
};
#endif

// A portable function (no convention keyword: decompiled game code, spec M9-D3), whose guest convention is C alone on
// every target, 32-bit x86 included, where its type says __cdecl whatever the original's convention.
template <auto F, CallConv C>
struct PortableAdapter;
template <typename R, typename... A, R (*F)(A...), CallConv C>
struct PortableAdapter<F, C> {
    static_assert(C != CallConv::None, "an adapter needs the original's convention");
    static void call(GuestFrame& f) { invoke<C>(F, f, std::index_sequence_for<A...>{}); }
};

// A parameter from dwords given directly (spec M20-D2): ECX, EDX, or the stack argument dwords in `words`, the first
// argument first, where argument() would read them from the frame and the guest stack.
template <CallConv C, size_t I, typename... A>
decltype(auto) word_argument(uint32_t ecx, uint32_t edx, const uint32_t* words) {
    using T = std::tuple_element_t<I, std::tuple<A...>>;
    constexpr Slot slot = Layout<C, A...>::slots()[I];
    if constexpr (slot.reg == 0) {
        return from_dwords<T>(ecx, 0);
    } else if constexpr (slot.reg == 1) {
        return from_dwords<T>(edx, 0);
    } else if constexpr (dwords_of<T>() == 2) {
        return from_dwords<T>(words[slot.offset / 4], words[slot.offset / 4 + 1]);
    } else {
        return from_dwords<T>(words[slot.offset / 4], 0);
    }
}

// A portable function called from dwords (spec M20-D2): what PortableAdapter<F, C> does, with ECX, EDX and the stack
// argument dwords given instead of read from the frame and the guest stack. Nothing is pushed or popped and no guest
// memory is touched (decompiled code calling decompiled code through the guest-call registry); the result goes into
// `f` where the adapter puts it, and the rest of `f` is left as it was.
template <auto F, CallConv C>
struct PortableWordInvoker;
template <typename R, typename... A, R (*F)(A...), CallConv C>
struct PortableWordInvoker<F, C> {
    static_assert(C != CallConv::None, "an invoker needs the original's convention");
    template <size_t... I>
    static void run(uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<R>) {
            F(word_argument<C, I, A...>(ecx, edx, words)...);
        } else {
            store_result<R>(f, F(word_argument<C, I, A...>(ecx, edx, words)...));
        }
    }
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f) {
        run(ecx, edx, words, f, std::index_sequence_for<A...>{});
    }
};

// A library function called from dwords (spec M20-D3): PortableWordInvoker for a function whose type may carry an
// x86 convention keyword (an XDK replacement's XBOXAPI or XFASTCALL), as Adapter is to PortableAdapter.
template <CallConv C, typename R, typename... A, typename Fn, size_t... I>
void call_from_words(Fn fn, uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f,
                     std::index_sequence<I...>) {
    if constexpr (std::is_void_v<R>) {
        fn(word_argument<C, I, A...>(ecx, edx, words)...);
    } else {
        store_result<R>(f, fn(word_argument<C, I, A...>(ecx, edx, words)...));
    }
}
template <auto F, CallConv C>
struct TypedWordInvoker;
#if defined(_M_IX86)
template <typename R, typename... A, R(__stdcall* F)(A...), CallConv C>
struct TypedWordInvoker<F, C> {
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f) {
        call_from_words<C, R, A...>(F, ecx, edx, words, f, std::index_sequence_for<A...>{});
    }
};
template <typename R, typename... A, R(__fastcall* F)(A...), CallConv C>
struct TypedWordInvoker<F, C> {
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f) {
        call_from_words<C, R, A...>(F, ecx, edx, words, f, std::index_sequence_for<A...>{});
    }
};
#endif
template <typename R, typename... A, R (*F)(A...), CallConv C>
struct TypedWordInvoker<F, C> {
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f) {
        call_from_words<C, R, A...>(F, ecx, edx, words, f, std::index_sequence_for<A...>{});
    }
};

// A result in EDX:EAX: 8 bytes that are not a double.
template <typename R>
constexpr bool is_wide_result() {
    if constexpr (std::is_void_v<R> || std::is_floating_point_v<R> || std::is_pointer_v<R>)
        return false;
    else
        return sizeof(R) == 8;
}

}  // namespace adapter_detail

// What a call of a function leaves besides its effects: the stack argument bytes, which the callee pops unless the
// convention is cdecl, and where the result is (EAX, EDX:EAX, or else ST0 or nowhere). The native host reproduces what
// the hybrid host's entry for a decompiled function keeps and copies around such a call (spec M14-D10), and checks
// that an override pops what the original's RET n does (spec M14-D11).
struct CallShape {
    uint32_t stack_bytes = 0;
    bool callee_pops = false;
    bool result_in_eax = false;
    bool result_in_edx = false;   // the high half of a 64-bit result
    // The argument bytes a call pops besides the return address: what the original's RET n pops.
    constexpr uint32_t popped() const { return callee_pops ? stack_bytes : 0; }
};

namespace adapter_detail {

template <CallConv C, typename R, typename... A>
constexpr CallShape shape_of() {
    return CallShape{Layout<C, A...>::stack_size(), C != CallConv::Cdecl,
                     !std::is_void_v<R> && !std::is_floating_point_v<R>, is_wide_result<R>()};
}

// The shape of F under C, whatever convention keyword F's type carries (a portable function's says __cdecl on x86).
template <auto F, CallConv C>
struct Shape;
#if defined(_M_IX86)
template <typename R, typename... A, R(__stdcall* F)(A...), CallConv C>
struct Shape<F, C> {
    static constexpr CallShape value = shape_of<C, R, A...>();
};
template <typename R, typename... A, R(__fastcall* F)(A...), CallConv C>
struct Shape<F, C> {
    static constexpr CallShape value = shape_of<C, R, A...>();
};
#endif
template <typename R, typename... A, R (*F)(A...), CallConv C>
struct Shape<F, C> {
    static constexpr CallShape value = shape_of<C, R, A...>();
};

}  // namespace adapter_detail

// The call shape of `F` under convention `C`: a library's replacement or a portable function standing in for an
// original of that convention.
template <auto F, CallConv C>
constexpr CallShape call_shape() {
    return adapter_detail::Shape<F, C>::value;
}

// The adapter of `F` under convention `C`.
template <auto F, CallConv C>
constexpr NativeEntry adapter() {
    return &adapter_detail::Adapter<F, C>::call;
}

// The adapter of a portable function `F` standing in for an original of convention `C` (spec M14-D11).
template <auto F, CallConv C>
constexpr NativeEntry portable_adapter() {
    return &adapter_detail::PortableAdapter<F, C>::call;
}

// A word invoker, as the native host's guest-call registry holds it (spec M20-D2).
using WordInvoker = void (*)(uint32_t ecx, uint32_t edx, const uint32_t* words, GuestFrame& f);

// The word invoker of a portable function `F` standing in for an original of convention `C`.
template <auto F, CallConv C>
constexpr WordInvoker portable_word_invoker() {
    return &adapter_detail::PortableWordInvoker<F, C>::call;
}

// The word invoker of a library function `F` under convention `C` (an XDK replacement, spec M20-D3).
template <auto F, CallConv C>
constexpr WordInvoker word_invoker() {
    return &adapter_detail::TypedWordInvoker<F, C>::call;
}

// The call shape of a portable function `F` standing in for an original of convention `C`.
template <auto F, CallConv C>
constexpr CallShape portable_call_shape() {
    return call_shape<F, C>();
}

#if defined(_M_IX86)
// The convention a function's type carries (on 32-bit x86 it is part of the type).
template <typename T>
struct ConventionOf;
template <typename R, typename... A>
struct ConventionOf<R(__stdcall*)(A...)> {
    static constexpr CallConv value = CallConv::Stdcall;
};
template <typename R, typename... A>
struct ConventionOf<R(__fastcall*)(A...)> {
    static constexpr CallConv value = CallConv::Fastcall;
};
template <typename R, typename... A>
struct ConventionOf<R(__cdecl*)(A...)> {
    static constexpr CallConv value = CallConv::Cdecl;
};
#else
// The adapter of `F` for a convention a table gives at run time (other targets have one function type for all
// three); nullptr for CallConv::None, and for CallConv::Thiscall, which no kernel export or XDK function has (a
// thiscall adapter is a decompiled method's, from portable_adapter).
template <auto F>
NativeEntry adapter_for(CallConv conv) {
    switch (conv) {
        case CallConv::Stdcall: return adapter<F, CallConv::Stdcall>();
        case CallConv::Fastcall: return adapter<F, CallConv::Fastcall>();
        case CallConv::Cdecl: return adapter<F, CallConv::Cdecl>();
        case CallConv::Thiscall:
        case CallConv::None: break;
    }
    return nullptr;
}
#endif

}  // namespace xkrnl
