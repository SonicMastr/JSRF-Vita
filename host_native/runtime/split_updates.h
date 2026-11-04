#pragma once
// Spec M25-D3, D4: the fork-join of per-object update loops onto a second core. The native update walk (task_walk.h,
// 0x00011070) asks split_update_run at each sibling whether a run of siblings starting there can be split: tasks whose
// update method (vtable +4) is a split class, that have no children, and that are in a state the class's table entry
// says touches nothing another instance touches beyond spec M25-D1/D2's thread-private state. The game thread runs the
// run's first half while a worker (pinned to CPU2 under --thread-layout m18) runs the second; the game thread waits for
// it and merges (game/src/split/split.h), then the walk goes on after the run's last task.
//
// The worker:
//   - is a host thread with no Xbox identity: it never enters the kernel. It runs translated code on a Cpu of its own
//     (adopt_thread_cpu: its thread_cpu(), which the guest-call service reads), loaded at each fork with the game
//     thread's registers, ESP moved to its own guest stack and fs:[0] (the exception list) to its own TIB dword;
//   - takes xmem::kSplitWorkerTag for good, so decompiled code reaches its private math and matrix state and staged
//     collision appends, and every host replacement refuses it (run_adapter, the guest service's XDK rows, game::kernel's
//     services, the task manager's mutators: a stop naming the function, game::unreachable);
//   - has its guest block in the image area past the XBE (commit_split_block): no arena allocation, so a run with the
//     split has the guest layout of one without (the deterministic hash compare relies on it).
// In deterministic mode no worker runs: the game thread runs the second half itself after the first, with the worker's
// tag and on the worker's Cpu state and guest stack, through the same code (spec M25-D4).
//
// At the join the game thread's registers become the worker's (what the serial run leaves after the run's last task),
// except ESP and the fs: bases; a register that points into the worker's guest stack is moved to the same place
// relative to the game thread's ESP, and the x87 sticky flags are the union of both halves' (merge_split_registers).
// Guest stack bytes below ESP stay the first half's: no hashed memory holds them, and the deterministic hash compare
// runs the second half on the worker's stack too, so a difference they made would show there.
#include <game/recomp/cpu.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <string>

namespace native {

// One split class: its update method (the +4 of its vtable) and whether a task of the class is in a state the split
// may run beside another instance (a read of the task's own fields).
struct SplitClass {
    uint32_t method;
    bool (*qualifies)(uint32_t task);
};
// 0x000AD7C0 (vtable 0x001CD6E8; the instance census of spec M25, s78): its state at +0xF4 selects the case of its
// jump table (0x000AD861, the table at 0x000ADBB8). States 1, 2, 3 and 5, and 4 while its counter (+0xF8) stays at or
// below 0x258, touch only the task, the D1/D2 state and the collision world's lists. State 0 (the first update) calls
// 0x000AD2D0, state 6 kills tasks through its parent's table (0x000B4090: 0x00011BE0, 0x00011C20), and state 4's
// counter passing 0x258 calls 0x000BA800 (an effect through virtual calls): those run on the game thread.
bool qualifies_0x000AD7C0(uint32_t task);
constexpr SplitClass kSplitClasses[] = {{0x000AD7C0, &qualifies_0x000AD7C0}};
constexpr uint32_t kSplitMinimumRun = 6;    // shorter runs run serially: the fork and join cost more than half of one
constexpr uint32_t kSplitMaximumRun = 256;  // a longer run is split at its first 256 tasks

// The worker's guest block (commit_split_block): its copy of the math and matrix libraries' block at +0, its TIB
// dword at +0x100, its matrix block at +0x200 (the scratch matrix, a spare, then kSplitCells cells), its guest stack
// from +0x1000 to the block's end.
constexpr uint32_t kSplitModuleOffset = 0x0000;
constexpr uint32_t kSplitTibOffset = 0x0100;
constexpr uint32_t kSplitMatricesOffset = 0x0200;
constexpr uint32_t kSplitCells = 16;   // the game's depth (0x0005F350 creates its stack 16 deep)
constexpr uint32_t kSplitStackOffset = 0x1000;
constexpr uint32_t kSplitBlockBytes = 0x21000;   // a 128 KB guest stack
// Bytes of the game thread's guest stack above ESP copied to the top of the worker's at each fork, so the second half
// sees the walk's frame and its callers' above its own, as on the game thread.
constexpr uint32_t kSplitStackWindow = 0x100;

// Where the boot puts the block: the first 64 KB boundary at or after the XBE image's end, when the block fits below
// `image_area_end` (kImageEnd); 0 otherwise.
uint32_t split_block_address(uint32_t image_end, uint32_t image_area_end);

using SplitTaskRunner = void (*)(game::recomp::Cpu& c);   // one sibling's update as the walk runs it (task_walk.h)

struct SplitConfig {
    xmem::GuestAddr block = 0;        // kSplitBlockBytes of committed, zeroed guest memory nothing else uses
    bool deterministic = false;       // both halves on the game thread, in order
    uint32_t host_stack_bytes = 0;    // the worker's host stack (a guest thread's)
    xplat_placement placement{};      // the worker's (host::ThreadRole::Split)
};
// Starts the split: the worker thread in normal mode. False with `error` when it cannot start.
bool start_split_updates(const SplitConfig& config, SplitTaskRunner runner, std::string& error);
void stop_split_updates();
bool split_updates_on();

// The walk's hook, at a sibling it is about to update (ESI the task, EAX its flags, not killed): true when it ran a
// split run starting there, leaving the Cpu as the serial walk leaves it after the run's last task (ESI that task);
// false, changing nothing, otherwise. On the worker, during a split, or while the split is off it is always false.
bool split_update_run(game::recomp::Cpu& c);

// The join's register merge (see above): `game` becomes `worker` except ESP and the fs: bases; a register inside the
// worker's guest stack [stack_low, stack_high) is moved by (game_esp - worker_esp), the two ESPs at the fork; the x87
// sticky flags (status bits 0-5) are `game`'s OR the worker's.
void merge_split_registers(game::recomp::Cpu& game, const game::recomp::Cpu& worker, uint32_t game_esp,
                           uint32_t worker_esp, uint32_t stack_low, uint32_t stack_high);

struct SplitCounts {
    uint64_t runs = 0;           // runs split
    uint64_t tasks = 0;          // tasks in them
    uint64_t worker_tasks = 0;   // of those, the second halves'
    uint64_t short_runs = 0;     // runs of split classes shorter than kSplitMinimumRun, run serially
    uint64_t refused = 0;        // runs the matrix stack's state kept serial (game::split::begin_worker)
    uint64_t waited_ns = 0;      // the game thread's waits for the worker
};
SplitCounts split_counts();

}  // namespace native
