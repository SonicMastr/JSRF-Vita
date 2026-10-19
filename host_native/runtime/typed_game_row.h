#pragma once
// The compile-time game-row bridge (spec M14-D10, M18-D7 T5.1): a decompiled function's call from translated code,
// for a function, convention and call shape known when it is compiled. It leaves exactly what the generic bridge,
// run_game_row (overrides.cpp), leaves: the same guest stack bytes, the same registers, the same stack floor for the
// guest code the function calls. Every selected row's dispatch slot runs it (boot.cpp, game_overrides.cpp), and the
// native hot paths call it for the decompiled helpers they bind at compile time (AGENTS "Recompiling game code").
//
// Why it is cheaper than run_game_row: the generic bridge reads the row's shape at run time, copies a variable number
// of argument bytes with memcpy (which newlib on the Vita sends to SceLibKernel's sceClibMemcpy), reloads the guest
// base after every store, and calls the adapter through a pointer from one call site that every row shares, so the
// branch predictor cannot learn its target. Here the shape is a constant, the guest stack is written with fixed-size
// moves from one base, and the function is called directly. Before this bridge a crossing cost 0.36-0.42 us on the
// device, about 30,000 of them a tick in the heavy window and the Dogenzaka stage (M18 T6 profile, section 3).
#include <game/recomp/cpu.h>
#include <xkrnl/adapter.h>
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>

#include "overrides.h"

// Direct<F, C>::run is inlined into each bridge that calls it, so its code is compiled with the options of the source
// that instantiates the bridge (host_native/CMakeLists.txt, JSRF_BRIDGE_OPTIONS), never taken from another source's
// out-of-line copy: attachment_install.cpp, for one, is compiled at -Os.
#if defined(_MSC_VER)
#define JSRF_BRIDGE_INLINE __forceinline
#else
#define JSRF_BRIDGE_INLINE inline __attribute__((always_inline))
#endif

namespace native {
namespace typed_game_row_detail {

// The bridge's body when no write observer is installed (game::recomp::g_write_hook is null), for a portable function
// R F(A...) standing in for an original of convention C (spec M9-D3).
template <auto F, xkrnl::CallConv C>
struct Direct;
template <typename R, typename... A, R (*F)(A...), xkrnl::CallConv C>
struct Direct<F, C> {
    static constexpr xkrnl::CallShape kShape = xkrnl::portable_call_shape<F, C>();
    static constexpr uint32_t kArgumentBytes = kShape.stack_bytes;
    static constexpr uint32_t kArgumentWords = kArgumentBytes / 4;
    static_assert(kArgumentBytes % 4 == 0, "x86 stack arguments are whole dwords");
    // What the hybrid host's register-keeping entry and its stack switch leave below the caller's return address at E
    // (host/patch/register_keeper.cpp, libs/xkrnl/src/x86/stack_switch.cpp; run_game_row lists them), as one block,
    // from its lowest address:
    //   +0                 the switch's save area: EDX, ECX, EAX, EDI, ESI, EBP, with 0 written over EDX and EAX
    //                      (the switch does so, spec M14-D10);
    //   +24                the switch's target slot, zeroed;
    //   +28                the keeper's CALL's return address, zeroed (run_game_row's keeper_return);
    //   +32                the copies of the stack arguments;
    //   +32 + their bytes  the keeper's saved EDX and ECX, and EAX when the result is not in EAX. It ends at E.
    // The function runs with ESP at the block's start, so guest code it calls runs below the block.
    static constexpr uint32_t kCopies = 32;
    static constexpr uint32_t kKept = kCopies + kArgumentBytes;
    static constexpr uint32_t kBlockBytes = kKept + (kShape.result_in_eax ? 8 : 12);

    // A dword of guest memory at guest address `address`, from the base read once at entry: base plus a 32-bit guest
    // address in integer arithmetic, as xmem::host computes it, so a base of 0 (the hybrid host's, a test's) and a
    // 32-bit host's sum that wraps are well defined; pointer arithmetic on a null or wrapping base would not be.
    // Unaligned and little-endian, as x86 allows.
    static uint32_t load(uintptr_t base, uint32_t address) {
        uint32_t value;
        std::memcpy(&value, reinterpret_cast<const void*>(base + address), 4);
        return value;
    }
    static void store(uintptr_t base, uint32_t address, uint32_t value) {
        std::memcpy(reinterpret_cast<void*>(base + address), &value, 4);
    }

    // Parameter I, from the registers and the stack argument dwords where xkrnl's layout puts it and with its
    // conversions (adapter.h), as PortableAdapter<F, C> reads it. The adapter reads the copies; `words` holds the same
    // values, read from the originals, which nothing writes in between.
    template <size_t I>
    static decltype(auto) argument(uint32_t ecx, uint32_t edx, const uint32_t* words) {
        using T = std::tuple_element_t<I, std::tuple<A...>>;
        constexpr xkrnl::adapter_detail::Slot slot = xkrnl::adapter_detail::Layout<C, A...>::slots()[I];
        if constexpr (slot.reg == 0) {
            return xkrnl::adapter_detail::from_dwords<T>(ecx, 0);
        } else if constexpr (slot.reg == 1) {
            return xkrnl::adapter_detail::from_dwords<T>(edx, 0);
        } else if constexpr (xkrnl::adapter_detail::dwords_of<T>() == 2) {
            return xkrnl::adapter_detail::from_dwords<T>(words[slot.offset / 4], words[slot.offset / 4 + 1]);
        } else {
            return xkrnl::adapter_detail::from_dwords<T>(words[slot.offset / 4], 0);
        }
    }
    template <size_t... I>
    static R invoke(uint32_t ecx, uint32_t edx, const uint32_t* words, std::index_sequence<I...>) {
        // Marked used: a function with no register or no stack parameter reads only some of them.
        static_cast<void>(ecx);
        static_cast<void>(edx);
        static_cast<void>(words);
        return F(argument<I>(ecx, edx, words)...);
    }

    JSRF_BRIDGE_INLINE static void run(game::recomp::Cpu& cpu) { run_on(cpu, cpu); }

    // The body over a register view `r`: the Cpu itself, or a native body's registers in locals (any object with the
    // fields eax, ecx, edx, esp, ebp, esi and edi; billboard_group.h), which the bridge reads and writes in place of
    // the Cpu's. ST0 and returns_float go to the Cpu either way. With a view other than the Cpu, the Cpu's general
    // registers are stale while the function runs, so the function must call no guest code (the six helpers of the
    // billboard group are pure matrix and math functions).
    template <class Registers>
    JSRF_BRIDGE_INLINE static void run_on(Registers& r, game::recomp::Cpu& cpu) {
        const uint32_t entry_sp = r.esp;
        const uint32_t eax = r.eax, ecx = r.ecx, edx = r.edx;
        const uintptr_t base = xmem::base();
        // The stack arguments, above the caller's return address; the block ends below it, so writing the block cannot
        // change them.
        uint32_t words[kArgumentWords == 0 ? 1 : kArgumentWords];
        for (uint32_t i = 0; i < kArgumentWords; ++i) words[i] = load(base, entry_sp + 4 + 4 * i);
        // The block. With no observer the order of these writes cannot be seen: they do not overlap, and nothing runs
        // until all of them are done.
        const uint32_t block = entry_sp - kBlockBytes;
        store(base, block + 0, 0);   // the save area's EDX and EAX: 0, as the switch writes them (run_game_row)
        store(base, block + 4, ecx);
        store(base, block + 8, 0);
        store(base, block + 12, r.edi);
        store(base, block + 16, r.esi);
        store(base, block + 20, r.ebp);
        store(base, block + 24, 0);
        store(base, block + 28, 0);
        for (uint32_t i = 0; i < kArgumentWords; ++i) store(base, block + kCopies + 4 * i, words[i]);
        store(base, block + kKept, edx);
        store(base, block + kKept + 4, ecx);
        if constexpr (!kShape.result_in_eax) store(base, block + kKept + 8, eax);
        r.esp = block;
        // The result where the adapter puts it (adapter.h store_result): EAX, EDX:EAX, or ST0 with returns_float.
        xkrnl::GuestFrame frame;
        frame.eax = eax;
        frame.edx = edx;
        if constexpr (std::is_void_v<R>)
            invoke(ecx, edx, words, std::index_sequence_for<A...>{});
        else
            xkrnl::adapter_detail::store_result<R>(frame, invoke(ecx, edx, words, std::index_sequence_for<A...>{}));
        // The keeper zeroes its own return address, which the switch moved over the last argument copy when the callee
        // pops its arguments. After the call, because the function may have written there (an output in its caller's
        // frame), and through store32, which reads the base and the observer as they are now, as run_game_row does.
        if constexpr (kShape.callee_pops && kArgumentBytes != 0)
            game::recomp::store32(block + 28 + kArgumentBytes, 0);
        r.eax = kShape.result_in_eax ? frame.eax : eax;
        r.ecx = ecx;
        r.edx = kShape.result_in_edx ? frame.edx : edx;
        r.esp = entry_sp + 4 + kShape.popped();
        if (frame.returns_float) cpu.st0 = frame.st0;
        cpu.returns_float = frame.returns_float;
    }
};

}  // namespace typed_game_row_detail

// A decompiled function's call through its compile-time bridge. With a write observer installed (a qualification
// build's, a test's) it runs the generic bridge, whose writes the observer sees one at a time, each before its bytes
// change (tests/native/test_stack_residue.cpp has their order); with none, the direct body.
template <auto F, xkrnl::CallConv C>
void run_typed_game_row(game::recomp::Cpu& cpu) {
    if (game::recomp::g_write_hook) {
        run_game_row(cpu, xkrnl::portable_adapter<F, C>(), xkrnl::portable_call_shape<F, C>());
        return;
    }
    typed_game_row_detail::Direct<F, C>::run(cpu);
}

// run_typed_game_row for a caller that has proved there is no write observer for the whole call (a null
// game::recomp::g_write_hook, checked at startup, and helpers that call no guest code and set none): the direct body
// without the check (M16 native attachment, private run 369).
template <auto F, xkrnl::CallConv C>
void run_unobserved_typed_game_row(game::recomp::Cpu& cpu) {
    typed_game_row_detail::Direct<F, C>::run(cpu);
}

// run_unobserved_typed_game_row on a native body's registers in locals (billboard_group.h): the bridge reads and
// writes the general registers in `r` in place of the Cpu's and leaves what run_unobserved_typed_game_row leaves in
// them, the guest stack and the Cpu's ST0 and returns_float; the Cpu's own general registers stay as they were. So the
// body need not write its registers to the Cpu and read them back around the call. Preconditions: those of
// run_unobserved_typed_game_row, and a function that calls no guest code (it would see the Cpu's stale registers).
template <auto F, xkrnl::CallConv C, class Registers>
JSRF_BRIDGE_INLINE void run_unobserved_typed_game_row_on(Registers& r, game::recomp::Cpu& cpu) {
    typed_game_row_detail::Direct<F, C>::run_on(r, cpu);
}

}  // namespace native
