#pragma once
// Compile-time M14-D10 game-row bridge. Use only for explicitly owned mappings;
// argument copies, keeper/switch residue and guest callback floor stay exact.
#include <game/recomp/cpu.h>
#include <xkrnl/adapter.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>

namespace native {
namespace typed_game_row_detail {
template <size_t N>
inline void save(uint32_t address, const uint32_t (&words)[N]) {
    // M14-D10 and run_game_row: private spans are contiguous. Observer writes
    // remain downward, with each store resolving the base after its callback.
    if (!game::recomp::g_write_hook) {
        std::memcpy(xmem::host<uint8_t>(address), words, sizeof words);
        return;
    }
    for (size_t i = N; i-- > 0;)
        game::recomp::store32(address + uint32_t(i * 4), words[i]);
}
template <uint32_t Bytes>
inline void copy_arguments(uint32_t destination, uint32_t source) {
    if constexpr (Bytes != 0) {
        // The original arguments are above the return address; copies are
        // below the saved registers, so the two spans cannot overlap.
        if (!game::recomp::g_write_hook) {
            std::memcpy(xmem::host<uint8_t>(destination), xmem::host<uint8_t>(source), Bytes);
            return;
        }
        for (uint32_t i = 0; i < Bytes; i += 4)
            game::recomp::store32(destination + i, game::recomp::load32(source + i));
    }
}
}

template <auto F, xkrnl::CallConv C>
void run_typed_game_row(game::recomp::Cpu& cpu) {
    // Specialize only the existing M14-D10 keeper/switch semantics. The known
    // function and shape let the compiler remove generic shape loads, branches
    // and adapter indirection. Guest stack residue and callback floor remain.
    constexpr auto shape = xkrnl::portable_call_shape<F, C>();
    constexpr uint32_t args = shape.stack_bytes;
    const uint32_t entry_sp = cpu.esp;
    const uint32_t eax = cpu.eax, ecx = cpu.ecx, edx = cpu.edx;
    uint32_t stack = entry_sp;
    if constexpr (shape.result_in_eax) {
        const uint32_t kept[] = {edx, ecx};
        stack -= sizeof kept;
        typed_game_row_detail::save(stack, kept);
    } else {
        const uint32_t kept[] = {edx, ecx, eax};
        stack -= sizeof kept;
        typed_game_row_detail::save(stack, kept);
    }
    typed_game_row_detail::copy_arguments<args>(stack - args, entry_sp + 4);
    const uint32_t keeper_return = stack - args - 4;
    const uint32_t saved[] = {edx, ecx, eax, cpu.edi, cpu.esi, cpu.ebp, 0, 0};
    typed_game_row_detail::save(keeper_return - 28, saved);
    xkrnl::GuestFrame frame;
    frame.eax = eax;
    frame.ecx = ecx;
    frame.edx = edx;
    frame.esp = keeper_return;
    cpu.esp = keeper_return - 28;
    xkrnl::adapter_detail::PortableAdapter<F, C>::call(frame);
    if constexpr (shape.callee_pops && args != 0)
        game::recomp::store32(keeper_return + args, 0);
    cpu.eax = shape.result_in_eax ? frame.eax : eax;
    cpu.ecx = ecx;
    cpu.edx = shape.result_in_edx ? frame.edx : edx;
    cpu.esp = entry_sp + 4 + (shape.callee_pops ? args : 0);
    if (frame.returns_float) cpu.st0 = frame.st0;
    cpu.returns_float = frame.returns_float;
}

namespace typed_game_row_detail {
// Whether the unobserved bridge handles a result of type R: none, a float in ST0, or an integer of 4 bytes or fewer
// in EAX.
template <typename R>
constexpr bool unobserved_result() {
    if constexpr (std::is_void_v<R> || std::is_floating_point_v<R>)
        return true;
    else
        return (std::is_integral_v<R> || std::is_enum_v<R>) && sizeof(R) <= 4;
}

// run_unobserved_typed_game_row's body, for a portable function R F(A...) (spec M9-D3).
template <auto F, xkrnl::CallConv C>
struct Unobserved;
template <typename R, typename... A, R (*F)(A...), xkrnl::CallConv C>
struct Unobserved<F, C> {
    static constexpr xkrnl::CallShape shape = xkrnl::portable_call_shape<F, C>();
    static_assert(!shape.result_in_edx, "a 64-bit result needs run_typed_game_row");
    static_assert(unobserved_result<R>(), "the unobserved bridge returns nothing, a float in ST0 or an integer in EAX");

    // The helper's arguments, read with xkrnl's own layout and conversions (adapter.h) from the registers and the
    // argument copies above `frame.esp`, as PortableAdapter<F, C> reads them.
    template <size_t... I>
    static R invoke(const xkrnl::GuestFrame& frame, std::index_sequence<I...>) {
        return F(xkrnl::adapter_detail::argument<C, I, A...>(frame)...);
    }

    static void run(game::recomp::Cpu& cpu) {
        constexpr uint32_t args = shape.stack_bytes;
        const uint32_t entry_sp = cpu.esp;
        const uint32_t eax = cpu.eax, ecx = cpu.ecx, edx = cpu.edx;
        // The same guest stack as run_typed_game_row: the keeper's saves, the argument copies, its zeroed return
        // address, the switch's zeroed target slot and its save area. With no observer each span is one memcpy.
        uint32_t stack = entry_sp;
        if constexpr (shape.result_in_eax) {
            const uint32_t kept[] = {edx, ecx};
            stack -= sizeof kept;
            std::memcpy(xmem::host<uint8_t>(stack), kept, sizeof kept);
        } else {
            const uint32_t kept[] = {edx, ecx, eax};
            stack -= sizeof kept;
            std::memcpy(xmem::host<uint8_t>(stack), kept, sizeof kept);
        }
        if constexpr (args != 0) {
            // The originals are above the caller's return address, the copies below the keeper's saves: no overlap.
            std::memcpy(xmem::host<uint8_t>(stack - args), xmem::host<uint8_t>(entry_sp + 4), args);
        }
        const uint32_t keeper_return = stack - args - 4;
        const uint32_t saved[] = {edx, ecx, eax, cpu.edi, cpu.esi, cpu.ebp, 0, 0};
        std::memcpy(xmem::host<uint8_t>(keeper_return - 28), saved, sizeof saved);
        cpu.esp = keeper_return - 28;
        xkrnl::GuestFrame frame;   // only the fields argument() reads
        frame.ecx = ecx;
        frame.edx = edx;
        frame.esp = keeper_return;
        // The keeper zeroes its own return address, moved over the last argument copy, after the call: the helper may
        // have written its output there, so the zero must follow the call, not be folded into the saves above.
        const auto zero_keeper_return = [keeper_return] {
            // Clang warns that the capture is unused (-Wunused-lambda-capture) in the shapes whose branch below is
            // discarded; the cast marks it used in every shape.
            static_cast<void>(keeper_return);
            if constexpr (shape.callee_pops && args != 0) {
                const uint32_t zero = 0;
                std::memcpy(xmem::host<uint8_t>(keeper_return + args), &zero, sizeof zero);
            }
        };
        if constexpr (std::is_void_v<R>) {
            invoke(frame, std::index_sequence_for<A...>{});
            zero_keeper_return();
            cpu.eax = eax;
        } else if constexpr (std::is_floating_point_v<R>) {
            const double result = double(invoke(frame, std::index_sequence_for<A...>{}));   // ST0 holds a double
            zero_keeper_return();
            cpu.eax = eax;
            cpu.st0 = result;
        } else {
            const R result = invoke(frame, std::index_sequence_for<A...>{});
            zero_keeper_return();
            // Extended from the type's width, as adapter.h's store_result does.
            if constexpr (xkrnl::adapter_detail::is_signed_value<R>())
                cpu.eax = uint32_t(int32_t(result));
            else
                cpu.eax = uint32_t(result);
        }
        cpu.ecx = ecx;
        cpu.edx = edx;
        cpu.esp = entry_sp + 4 + (shape.callee_pops ? args : 0);
        cpu.returns_float = std::is_floating_point_v<R> ? 1u : 0u;
    }
};
}  // namespace typed_game_row_detail

// run_typed_game_row for a caller that has proved there is no write observer for the whole call (a null
// game::recomp::g_write_hook, checked at startup, and helpers that call no guest code and set none). It leaves exactly
// what run_typed_game_row leaves, but stores without the observer branch and reads the helper's arguments without
// going through the adapter's GuestFrame result path (M16 native attachment, private run 369).
template <auto F, xkrnl::CallConv C>
void run_unobserved_typed_game_row(game::recomp::Cpu& cpu) {
    typed_game_row_detail::Unobserved<F, C>::run(cpu);
}
}
