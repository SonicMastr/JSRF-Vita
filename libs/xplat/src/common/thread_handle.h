#pragma once
// An xplat_thread (xplat.h): a thread SDL created, or on the PS Vita one xplat created itself with a priority and CPU
// mask (xplat_thread_create_placed, src/vita/thread_placed.cpp). src/sdl/thread.cpp joins and detaches both kinds.
#include <cstdint>

#include "xplat/xplat.h"

struct SDL_Thread;

struct xplat_thread {
    SDL_Thread* sdl = nullptr;   // xplat_thread_create, and xplat_thread_create_placed off the Vita
    void* placed = nullptr;      // the Vita's xplat_thread_create_placed: its PlacedThread record
};

namespace xplat::detail {

// The Vita's placed threads (src/vita/thread_placed.cpp; on no other target).
int placed_join(xplat_thread* thread);
void placed_detach(xplat_thread* thread);
uint64_t placed_id(const xplat_thread* thread);

// Another thread's priority by its xplat_thread_current_id() (per-OS: src/vita/thread_placed.cpp,
// src/win32/thread_priority.cpp, src/posix/thread_priority.cpp). 1 on success.
int set_thread_priority_by_id(uint64_t id, xplat_placement placement);

}  // namespace xplat::detail
