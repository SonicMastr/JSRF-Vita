#pragma once
// Spec M19-D4, stage 2 task 2: the transform scratch 0x00231D40..0x002322E0 (the output of matrix::transform_points
// 0x001BABA0) under one lock while the draw thread overlaps the next update.
//
// The address is an immediate in 19 functions (scan of the translation, 2026-10-20): each passes it to transform_points
// and reads the points back within the same call, on the draw side and on the update side. Translated code cannot be
// given a per-thread copy of an immediate, so each of the 19 functions runs under one recursive lock instead: the
// wrapper takes it, calls whatever the function's slot held (its translation or its decompiled bridge) and releases
// it, so one thread's write-then-read of the scratch never interleaves with the other's. One reader outlives the call:
// 0x000A6DC0 keeps the scratch's address in its object at +0x89C, and what it reads there later may be the other
// thread's points. That is accepted (spec M19-D4: a read a step newer or torn, as MH3's are).
//
// Installed only for --draw-thread overlap: serial and off leave every slot as it is.
#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// The 19 functions that address the scratch, translated ones first, then decompiled rows.
constexpr uint32_t kScratchUsers[] = {
    0x00014370, 0x00015D90, 0x00016040, 0x00047160, 0x00047230, 0x000A6DC0, 0x000BFF60, 0x000CFCE0, 0x000D27F0,
    0x000E45D0, 0x000EB870, 0x000EDC30,
    0x0003A920, 0x0003B420, 0x0003B5A0, 0x0003B640, 0x0003B6A0, 0x0003B6F0, 0x0003B790,
};
constexpr uint32_t kScratchBegin = 0x00231D40;
constexpr uint32_t kScratchEnd = 0x002322E0;

// Wraps the slot of each address in `addresses` with the lock, keeping what the slot held. False with `error` when the
// translation has no slot there or the wrappers run out.
bool install_scratch_lock(const uint32_t* addresses, size_t count, std::string& error);
// Forgets the wrappers (tests, after clear_overrides has put the translations back).
void clear_scratch_lock();
// The calling thread's depth inside wrapped functions: 0 outside them. A join (stage 3) checks it, because a thread
// that waited for the draw while holding the lock would deadlock with a draw that wants it.
uint32_t scratch_lock_depth();

}  // namespace native
