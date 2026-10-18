#pragma once
// The census registry's entry points for xplat's own thread code (src/sdl/thread.cpp): xplat_thread_create registers
// each thread it starts by the id SDL gives it, and xplat_thread_join removes it.
#include <cstdint>

namespace xplat::detail {
void register_thread(uint64_t id, const char* name);
void unregister_thread(uint64_t id);
}  // namespace xplat::detail
