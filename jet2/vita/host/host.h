// The start of the program built from the decompiled game (spec M28): what main.cpp takes from the files beside it.
//
// Nothing here loads or translates the XBE: the game is ordinary ARM code in this program, its platform calls are
// bound to the repository's libraries by linker alias, and xmem's base is 0 (spec M28-D8), so a guest address is a
// native pointer. host_native/boot.cpp is the model for the order of the set-up.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include "cli.h"

namespace jet2::host {

// ---- main.cpp ----

// Logs `line` and ends the process with `code`. Guest threads may still be running, so nothing is torn down.
[[noreturn]] void end_process(uint32_t code, const std::string& line);

// ---- memory_budget.cpp ----

// The kernel's arena: the 32 MB low pool plus 64 MB for the guest's allocations (contiguous memory for textures and
// vertex buffers, the XAPI heap). Retail Xboxes have 64 MB in all, so the game's own allocations fit.
constexpr size_t kArenaBytes = size_t(96) << 20;
// The newlib heap. It holds what the recompiled build kept in guest memory: the game's operator new is malloc
// (JSRF/Core/GameHelpers.cpp), besides the renderer's and the host's own allocations (about 33 MB there).
constexpr uint32_t kHeapBytes = 80u << 20;
// Host stack of a guest thread: native code runs on it, with no separate guest stack.
constexpr uint32_t kGuestThreadStackBytes = 512u << 10;
// The game's main thread (XAPI's mainXapiStartup, then the game's main loop) runs on the kernel's entry thread.
constexpr uint32_t kGameStackBytes = 1u << 20;

// Reports an allocation failure of the newlib heap before the process ends.
void install_allocation_failure_handler();
// Allocates the arena's memory block and gives it to the kernel. The kernel cannot reserve its own on the Vita: it asks
// for memory below 2 GB (libs/xkrnl/src/arena.cpp), and user memory blocks lie above it.
bool reserve_arena(xkrnl::GuestArenaRange& arena, std::string& err);

// ---- xbe_header.cpp ----

// Fills jet2_xbe_header from the headers of the user's default.xbe (the decompiled XAPI reads them: heap and stack
// sizes, title ID, title name), and refuses any other title.
bool load_xbe_header(const std::filesystem::path& xbe, std::string& err);

// ---- guest_caller.cpp ----

// Makes the kernel call game routines (thread starts, APCs, DPCs, callbacks) as the native functions they are.
void install_native_guest_caller();

// ---- game_entry.cpp ----

// The address of the function the kernel's entry thread starts with.
xkrnl::EntryPoint game_entry_point();

// ---- renderer.cpp ----

// Creates the window, the renderer, the input and the audio, starts the game and runs the render loop until the run
// ends, then ends the process.
// `arena` is the guest arena the kernel was given: the gxm renderer draws quiet vertex buffers where they lie in it.
// Gives the game thread `placement` when it starts (game_entry.cpp). Before the entry thread starts.
void place_game_thread(const xplat_placement& placement);
// The monotonic time of the last presented frame, 0 before the first (renderer.cpp).
uint64_t last_present_ns();
// Logic catch-up (catch_up_tick.cpp): the most game ticks per shown frame (--catch-up; 1 = off), set before the game
// starts, and the ticks the game's main loop has run.
void set_catch_up(uint32_t most_ticks_per_frame);
uint64_t game_tick_count();
[[noreturn]] void run_game(const ::host::Options& options, xkrnl::Kernel& kernel, const xkrnl::GuestArenaRange& arena);

}  // namespace jet2::host
