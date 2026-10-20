#pragma once
// Spec M19-D4, stage 2 task 2: the transform scratch 0x00231D40..0x002322E0 (the output of matrix::transform_points
// 0x001BABA0) while the overlapped draw thread runs.
//
// The address is an immediate in 19 functions (scan of the translation, 2026-10-20): each passes it to transform_points
// and reads the points back within the same call. Translated code cannot be given a per-thread copy of an immediate, so
// the two threads must not run these functions at once. They do not, through one rule: on any thread but the draw
// thread (xmem::thread_tag()), each of the 19 calls the hook first, which joins the open draw job; on the draw thread it
// runs as it is. There is no lock, so nothing here can deadlock: the game thread waits for the draw, and the draw never
// waits for the game thread. One reader outlives the call: 0x000A6DC0 keeps the scratch's address in its object at
// +0x89C, and what it reads there later may be the other thread's points. That is accepted (spec M19-D4: a read a step
// newer or torn, as MH3's are).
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

// What a scratch user calls first on any thread but the draw thread.
using ScratchHook = void (*)();

// Wraps the slot of each address in `addresses`, keeping what the slot held (its translation or its decompiled bridge)
// and calling `hook` before it off the draw thread. False with `error` when the translation has no slot there or the
// wrappers run out.
bool install_scratch_hook(const uint32_t* addresses, size_t count, ScratchHook hook, std::string& error);
// Forgets the wrappers and the hook (tests, after clear_overrides has put the translations back).
void clear_scratch_hook();

}  // namespace native
