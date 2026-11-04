#pragma once
// Spec M25-D1, D2: the state the split worker keeps apart from the game thread while it runs the second half of a run
// of update tasks (host_native/runtime/split_updates.h), and the merge that makes guest memory what the serial run
// leaves.
//
// The worker is the thread whose xmem::thread_tag() is xmem::kSplitWorkerTag. In deterministic mode the game thread
// itself takes that tag for the second half, after the first, so both modes run the same code here.
//
// D1, the math and matrix libraries' globals. Their writable dwords lie in one block, 0x00264B80-0x00264C13:
//   0x00264B80  math::kGeometryResult (the plane and triangle functions' result)
//   0x00264BA4  the angle table's address (read-only while the game runs: written only when the table is built)
//   0x00264BA8  the saved angle-table record (save_angle_table, 12 bytes)
//   0x00264BB4  math::kResult, the result dword most math functions store; rng_next_unit keeps its value there too
//   0x00264BB8-0x00264BD7  seven more dwords create_angle_table clears with it
//   0x00264BD8  matrix::rotate_axis's cosine (written, then read back in the same call)
//   0x00264BDC-0x00264BF7  matrix::look_at's scratch (written, then read back in the same call)
//   0x00264BF8-0x00264C13  the matrix stack's globals (matrix.h: the saved record, the cell pointer, the scratch matrix,
//               the block and the current cell)
// The worker reaches its own copy of the block (WorkerState::module) and its own matrix block (WorkerState::block):
// stack_global (matrix.h) and module_load/module_store (below) redirect it. Only decompiled code (the 41 MMATRIX rows,
// the math library) references these addresses (spec M19-D4's check of the translation, and the M19 notes for
// 0x00264BB4), so the redirect covers every access while those rows are selected; the split refuses to start
// otherwise (split_updates.cpp).
//
// D2, the collision world's seven lists (game/src/collision/collision.h). The worker's appends go to a staged chain per
// list; the merge splices each chain onto its list.
//
// The merge (merge_worker) relies on the worker's half being the later half in serial order, so the serial run's final
// value of anything both halves write is the worker's last write:
//   - the matrix cells: the worker writes every cell from the one it starts at (load_identity at each task, which
//     notes it) to the deepest it pushed (push and push_identity write the whole new cell), and nothing above; those
//     cells are copied to the game's block, and the game's current cell is put at the worker's depth. A cell below the
//     start that a pop reached is copied too: the game half does not change those, so the worker's copy is the serial
//     value whether the worker wrote it or not. A worker that ran no task (all of its tasks killed) copies none;
//   - the scratch matrix, when the worker built in it (rotate_axis, rotate_quaternion);
//   - each module dword the worker stored (a bit per dword in WorkerState::written);
//   - each list's staged chain: its first item goes where the list's last link points (the game half's last item's
//     next link, or the head), and the list's last link becomes the chain's.
// What the worker reads it does not write first comes from the copy made at begin_worker: the matrix cells below its
// starting cell, which the game half does not change (each task starts at that depth and pushes and pops in pairs;
// the native walk checks the game half ends there), the angle table's address, the scratch matrix before it builds.
//
// Operations the merge cannot place stop the run (game::unreachable) on the worker: saving or restoring the matrix
// stack or the angle table, creating or freeing either, the random-number generator (its sequence depends on the order
// of every call), and an append to a world other than 0x0022FCE8. The game thread never meets these checks.
#include <xmem/guest.h>
#include <xmem/thread_tag.h>

#include <cstdint>
#include <cstring>

namespace game::split {

constexpr xmem::GuestAddr kModuleBegin = 0x00264B80;
constexpr xmem::GuestAddr kModuleEnd = 0x00264C14;
constexpr uint32_t kModuleBytes = kModuleEnd - kModuleBegin;   // 0x94: 37 dwords
static_assert(kModuleBytes % 4 == 0 && kModuleBytes / 4 <= 64, "one bit a dword in WorkerState::written");
// The matrix stack's globals at the block's end (matrix.h kStackGlobalsBegin..kStackGlobalsEnd).
constexpr xmem::GuestAddr kStackGlobalsBegin = 0x00264BF8;
constexpr uint32_t kListCount = 7;   // collision::kListCount

// One list's staged chain: its first item (0: none yet) and the address of the last item's next link.
struct StagedList {
    xmem::GuestAddr first = 0;
    xmem::GuestAddr last_link = 0;
};

struct WorkerState {
    xmem::GuestAddr module = 0;      // the worker's copy of the module block (kModuleBytes of guest memory)
    xmem::GuestAddr block = 0;       // its matrix block: the scratch matrix, a spare, then `cells` cells (guest memory)
    uint32_t cells = 0;
    xmem::GuestAddr world = 0;       // the collision world whose lists are staged (0x0022FCE8)
    // Set by begin_worker, changed by the worker while it runs, read by merge_worker.
    uint64_t written = 0;            // bit i: the worker stored dword i of the module block
    xmem::GuestAddr start_cell = 0;  // the worker's current cell (a matrix address in its block) at begin_worker
    // The shallowest and deepest cells the worker reached through load_identity, push, push_identity or pop: the cells
    // the merge copies (none while deepest_cell is 0).
    xmem::GuestAddr shallowest_cell = 0;
    xmem::GuestAddr deepest_cell = 0;
    bool scratch_written = false;
    StagedList lists[kListCount];
};
inline WorkerState g_worker;

inline bool on_worker() {
    return xmem::thread_tag() == xmem::kSplitWorkerTag;
}

// Stops the run: `what` cannot run on the split worker (see above).
[[noreturn]] void unsupported(const char* what);
// unsupported(what) on the worker; nothing elsewhere.
inline void refuse_on_worker(const char* what) {
    if (on_worker()) unsupported(what);
}

// The address the calling thread reaches the module block's dword at `original` through.
inline xmem::GuestAddr module_address(xmem::GuestAddr original) {
    return on_worker() ? g_worker.module + (original - kModuleBegin) : original;
}
template <typename T>
T module_load(xmem::GuestAddr original) {
    T value;
    std::memcpy(&value, xmem::host<uint8_t>(module_address(original)), sizeof value);
    return value;
}
// A dword store into the module block; on the worker it also records that the worker wrote it.
template <typename T>
void module_store(xmem::GuestAddr original, T value) {
    static_assert(sizeof(T) == 4, "the module block's values are dwords");
    if (on_worker()) {
        g_worker.written |= uint64_t(1) << ((original - kModuleBegin) / 4);
        std::memcpy(xmem::host<uint8_t>(g_worker.module + (original - kModuleBegin)), &value, sizeof value);
        return;
    }
    std::memcpy(xmem::host<uint8_t>(original), &value, sizeof value);
}

// load_identity on the worker (the cell it wrote), and push, push_identity and pop (the cell they moved to).
inline void note_cell(xmem::GuestAddr cell) {
    if (g_worker.deepest_cell == 0) {
        g_worker.shallowest_cell = g_worker.deepest_cell = cell;
        return;
    }
    if (cell > g_worker.deepest_cell) g_worker.deepest_cell = cell;
    if (cell < g_worker.shallowest_cell) g_worker.shallowest_cell = cell;
}
// The scratch matrix's accessor on the worker (rotate.cpp): the worker builds in it.
inline void note_scratch() {
    g_worker.scratch_written = true;
}

// An append to the world at `world`'s list `list` (0..6) on the worker: `item` goes on the staged chain, linked through
// the dword at `next_link` (the caller clears that dword, as the append does).
void stage_append(xmem::GuestAddr world, uint32_t list, xmem::GuestAddr item, xmem::GuestAddr next_link);

// Prepares the worker's state for a split that starts now, on the game thread before either half runs: copies the
// module block to `module`, lays the worker's matrix stack over `block` (`cells` cells) at the game stack's depth with
// the game's cells up to the current one and its scratch matrix, and empties the staged chains. False, changing
// nothing guest-visible, when the game's stack is not one the worker can mirror: its cell pointer names another
// stack's cell (one restore_stack swapped in), its current cell lies outside its block, or it is deeper than `cells`.
bool begin_worker(xmem::GuestAddr module, xmem::GuestAddr block, uint32_t cells, xmem::GuestAddr world);
// The game thread, after both halves: makes guest memory what the serial run leaves (see above). False, merging
// nothing, when the worker's stack no longer names its own cell or block (which only the refused operations change).
bool merge_worker();
// The game stack's current cell, as an index from its first cell (for the walk's balance check).
uint32_t game_stack_depth();

}  // namespace game::split
