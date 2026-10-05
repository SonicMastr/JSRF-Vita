#pragma once
// The game state hashed every frame (spec M4b-D8, amendment A4; survey §9.4), as three regions of guest memory:
//   game_globals  0x001EB760-0x0027E074, the game's .data/.bss including the CRI/D3D/DSOUND globals (0x0025B760 and
//                 up; widened from 0x0025B760 in plan Task 8, survey §10.3), minus the debug object count 0x00251D40;
//   game_object   the 0x8840 bytes at *(0x0022FCE0), minus the profiling dwords +0x7C..+0x87 and +0x87B8..+0x87C7;
//   heap          every committed, readable page of every NtAllocateVirtualMemory reservation, in address order,
//                 minus the game object's profiling dwords (the game object lives in the heap; pre-flight P3).
// Excluded bytes are hashed as zeros. Never hashed: the low pool (host pointers), Mm* memory (D3D and DSOUND
// resources) and stacks.
// Spec M4b-D12: guest thread stacks are placed by the OS, differently on every run (M4b-R2), and game memory holds
// pointers into them. Before hashing or dumping, every such pointer is replaced by its depth below the top of its stack
// (normalize_stack_pointer), which is the same on every run of the same build.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lockstep/hasher/stack_pointers.h"

namespace host::lockstep {

constexpr uint32_t kGameGlobalsBegin = 0x001EB760;
constexpr uint32_t kGameGlobalsEnd = 0x0027E074;      // 0x0025B760 until plan Task 8: three runs agree with CRI/D3D/DSOUND globals (spec M4b-D8)
constexpr uint32_t kDebugObjectCount = 0x00251D40;    // "Object=%d", zeroed by the debug overlay of 0x00013A80
constexpr uint32_t kGameObjectPointer = 0x0022FCE0;   // the main loop's game object (0x00013F80 passes it to 0x00013A80)
constexpr uint32_t kGameObjectSize = 0x8840;
constexpr uint32_t kGameTickOffset = 0x87E0;          // incremented once per main-loop turn (end of 0x00013A80)

struct GuestRun {
    uint32_t address = 0;
    uint32_t size = 0;   // a multiple of 4
};
struct GuestRange {
    uint32_t begin = 0;   // guest addresses [begin, end), hashed as zero
    uint32_t end = 0;
};
// Stack-pointer normalisation (spec M4b-D12): the rule, its window and band, and normalize_stack_pointer(s) are in
// lockstep/hasher/stack_pointers.h (that library is optimised in every configuration, because the rule visits every dword of
// the 16 MB heap each frame).

struct Region {
    std::string name;
    std::vector<GuestRun> runs;
    std::vector<GuestRange> zeroed;          // sorted
    bool normalize_stack_pointers = false;   // spec M4b-D12; frame_regions sets it on every region
};

// Where guest bytes are: the identity in jsrf.exe (the XBE and the arena are mapped at their guest addresses), buffers
// in tests. nullptr when [address, address + size) cannot be read.
using GuestBytes = std::function<const uint8_t*(uint32_t address, uint32_t size)>;

uint32_t read_guest_dword(const GuestBytes& memory, uint32_t address);   // 0 if unreadable
// The three regions for this frame, in log order; game_object has no run while *(0x0022FCE0) is 0 (ruling R9).
std::vector<Region> frame_regions(const GuestBytes& memory, const std::vector<xkrnl::MemoryRun>& heap);
// Ruling R7: each run's address and size as two words, then its bytes with the zeroed ranges as zeros.
uint64_t hash_region(const Region& region, const GuestBytes& memory);
// One run's bytes as the hash sees them: stack pointers normalised, excluded ranges zero (the frame dump writes these).
std::vector<uint8_t> run_bytes(const Region& region, const GuestRun& run, const GuestBytes& memory);
// The game tick of spec M4b-D8: *(*(0x0022FCE0) + 0x87E0), or 0 before the game object exists.
uint32_t game_tick(const GuestBytes& memory);

}  // namespace host::lockstep
