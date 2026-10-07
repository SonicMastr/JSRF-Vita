#pragma once
// game::kernel's services on the native host (game/include/game/kernel.h, spec M11-D2): what the decompiled XAPI and
// CRT code calls in place of the kernel's import thunks. They are xkrnl's functions, as the hybrid host fills the
// table (game/hybrid/src/kernel_services.cpp); XAPI's own error stores, SetLastError (0x00146429) and
// XapiSetLastNTError (0x00146457), run as the game's translated code there, where the hybrid host runs their x86.
namespace native {

// Fills game::kernel's table; `fatal` stops the program with a message (game::unreachable). Call once before the game
// starts.
void install_game_kernel_services(void (*fatal)(const char* message));

}  // namespace native
