#pragma once
// Guest-stack pointer normalisation (spec M4b-D12), applied to every region before it is hashed or dumped. It lives in the
// hasher library, which is optimised in every configuration (CMakeLists.txt), because it visits every dword of the 16 MB
// heap each frame: in a Debug (/Od) build it cost about 30 ms of the 40 ms a hashed frame took.
#include <cstddef>
#include <cstdint>

namespace host::lockstep {

// Stack-pointer normalisation (spec M4b-D12). A dword v with kStackWindowLow <= v < kStackWindowHigh whose distance below
// the next 64 KB boundary, (0x10000 - (v & 0xFFFF)) & 0xFFFF, is at most kStackBand becomes 0xC0000000 | that distance.
// The OS reserves guest thread stacks in whole 64 KB blocks, so every stack top is such a boundary and a pointer into
// the top kStackBand bytes of any stack gets the same value in every run, wherever the OS put the stack. The rule does
// not look at where this run's stacks are, so game data that merely looks like a stack pointer (values read from
// files; ~180 of them in the heap) hashes the same in every run too, instead of changing with the stack layout.
// The rule is periodic, not a depth limit: it looks only at the distance to the next 64 KB boundary, so a pointer 0x100
// below a top and one 0x10100 below it (or a value in the window that is in no stack at all) get the same result, and
// the thread identity is gone. A pointer whose distance is more than kStackBand (the lower half of a 64 KB block) is
// left as it is, and so differs between runs if its stack moved.
constexpr uint32_t kStackWindowLow = 0x08000000;    // the OS put guest stacks anywhere in 0x093F0000-0x0F450000 (survey §10.0)
constexpr uint32_t kStackWindowHigh = 0x10000000;   // the guest arena starts here
constexpr uint32_t kStackBand = 0x8000;             // the rule is periodic: depth d and d + 64 KB, d + 128 KB ... give the same value
uint32_t normalize_stack_pointer(uint32_t dword);
// Applies normalize_stack_pointer to every aligned dword of bytes[0, size); a trailing partial dword is left alone.
void normalize_stack_pointers(uint8_t* bytes, size_t size);

}  // namespace host::lockstep
