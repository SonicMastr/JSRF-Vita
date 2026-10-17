#pragma once
// Compile-time M14-D10 game-row bridge. Use only for explicitly owned mappings;
// argument copies, keeper/switch residue and guest callback floor stay exact.
#include <game/recomp/cpu.h>
#include <xkrnl/adapter.h>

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
}
