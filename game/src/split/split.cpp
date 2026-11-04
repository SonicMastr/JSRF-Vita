// Spec M25-D1, D2: the split worker's private state and its merge (split.h).
#include "split/split.h"

#include <string>

#include "collision/collision.h"
#include "game/global.h"
#include "game/kernel.h"
#include "matrix/matrix.h"

namespace game::split {
namespace {

using matrix::Matrix;

constexpr uint32_t kMatrixBytes = sizeof(Matrix);
// A block's first cell: after the scratch matrix and the spare one (create_stack, init_thread_stack).
constexpr uint32_t kFirstCellOffset = 2 * kMatrixBytes;

// A stack global's address in a copy of the module block at `module`.
xmem::GuestAddr in_module(xmem::GuestAddr module, xmem::GuestAddr original) {
    return module + (original - kModuleBegin);
}
xmem::GuestAddr& word(xmem::GuestAddr address) {
    return *xmem::host<xmem::GuestAddr>(address);
}

}  // namespace

void unsupported(const char* what) {
    const std::string message = std::string("split worker: ") + what +
                                " cannot run beside the game thread (spec M25-D1); run with --split-updates off";
    game::unreachable(message.c_str());
}

void stage_append(xmem::GuestAddr world, uint32_t list, xmem::GuestAddr item, xmem::GuestAddr next_link) {
    if (world != g_worker.world || list >= kListCount) unsupported("an append to a collision world other than 0x0022FCE8");
    StagedList& chain = g_worker.lists[list];
    // The first item is remembered; each later one goes where the chain's last link points, the previous item's next
    // link, as the world's own append writes it.
    if (chain.first == 0) chain.first = item;
    else word(chain.last_link) = item;
    chain.last_link = next_link;
}

uint32_t game_stack_depth() {
    const xmem::GuestAddr first = global<xmem::GuestAddr>(matrix::kStackBlock) + kFirstCellOffset;
    return (global<xmem::GuestAddr>(matrix::kCurrentCell) - first) / kMatrixBytes;
}

bool begin_worker(xmem::GuestAddr module, xmem::GuestAddr block, uint32_t cells, xmem::GuestAddr world) {
    // The game's stack: its own cell variable (not one restore_stack swapped in), a current cell inside its block on a
    // matrix boundary, at a depth the worker's block holds.
    if (global<xmem::GuestAddr>(matrix::kCurrentCellPointer) != matrix::kCurrentCell) return false;
    const xmem::GuestAddr game_first = global<xmem::GuestAddr>(matrix::kStackBlock) + kFirstCellOffset;
    const xmem::GuestAddr game_cell = global<xmem::GuestAddr>(matrix::kCurrentCell);
    if (game_cell < game_first || (game_cell - game_first) % kMatrixBytes != 0) return false;
    const uint32_t depth = (game_cell - game_first) / kMatrixBytes;
    if (depth >= cells) return false;

    // The module block as it is now (the angle table's address and every value the worker reads before it writes),
    // then the worker's stack globals over its own block: block and scratch matrix at `block`, the current cell at the
    // game's depth, the cell pointer at the copy's own cell variable. The saved-stack record keeps the game's bytes:
    // the worker may not save or restore (split.h).
    std::memcpy(xmem::host<uint8_t>(module), xmem::host<const uint8_t>(kModuleBegin), kModuleBytes);
    const xmem::GuestAddr first = block + kFirstCellOffset;
    const xmem::GuestAddr cell = first + depth * kMatrixBytes;
    word(in_module(module, matrix::kStackBlock)) = block;
    word(in_module(module, matrix::kScratchMatrix)) = block;
    word(in_module(module, matrix::kCurrentCell)) = cell;
    word(in_module(module, matrix::kCurrentCellPointer)) = in_module(module, matrix::kCurrentCell);
    // The game's cells up to the current one (the worker reads those below its own) and its scratch matrix.
    std::memcpy(xmem::host<uint8_t>(first), xmem::host<const uint8_t>(game_first), (depth + 1) * kMatrixBytes);
    std::memcpy(xmem::host<uint8_t>(block), xmem::host<const uint8_t>(global<xmem::GuestAddr>(matrix::kScratchMatrix)),
                kMatrixBytes);

    g_worker.module = module;
    g_worker.block = block;
    g_worker.cells = cells;
    g_worker.world = world;
    g_worker.written = 0;
    g_worker.start_cell = cell;
    g_worker.shallowest_cell = 0;
    g_worker.deepest_cell = 0;
    g_worker.scratch_written = false;
    for (StagedList& chain : g_worker.lists) chain = StagedList{};
    return true;
}

bool merge_worker() {
    const WorkerState& w = g_worker;
    const xmem::GuestAddr first = w.block + kFirstCellOffset;
    const xmem::GuestAddr cell = word(in_module(w.module, matrix::kCurrentCell));
    if (word(in_module(w.module, matrix::kCurrentCellPointer)) != in_module(w.module, matrix::kCurrentCell) ||
        word(in_module(w.module, matrix::kStackBlock)) != w.block ||
        word(in_module(w.module, matrix::kScratchMatrix)) != w.block || cell < first ||
        (cell - first) % kMatrixBytes != 0)
        return false;
    if (w.deepest_cell != 0 && (w.shallowest_cell < first || w.deepest_cell >= first + w.cells * kMatrixBytes))
        return false;

    // The matrix cells the worker reached, from the shallowest to the deepest, then the current cell at the worker's
    // depth in the game's block.
    const xmem::GuestAddr game_first = global<xmem::GuestAddr>(matrix::kStackBlock) + kFirstCellOffset;
    if (w.deepest_cell != 0)
        std::memcpy(xmem::host<uint8_t>(game_first + (w.shallowest_cell - first)),
                    xmem::host<const uint8_t>(w.shallowest_cell), w.deepest_cell - w.shallowest_cell + kMatrixBytes);
    global<xmem::GuestAddr>(matrix::kCurrentCell) = game_first + (cell - first);
    if (w.scratch_written)
        std::memcpy(xmem::host<uint8_t>(global<xmem::GuestAddr>(matrix::kScratchMatrix)), xmem::host<const uint8_t>(w.block),
                    kMatrixBytes);

    // The module dwords the worker stored (never a stack global: those it changes only through the cell, above).
    for (uint32_t i = 0; i < kModuleBytes / 4; ++i)
        if (w.written & (uint64_t(1) << i))
            global<uint32_t>(kModuleBegin + 4 * i) = *xmem::host<const uint32_t>(w.module + 4 * i);

    // Each staged chain after the game half's items: where the list's last link points, then the list's last link.
    for (uint32_t list = 0; list < kListCount; ++list) {
        const StagedList& chain = w.lists[list];
        if (chain.first == 0) continue;
        xmem::GuestAddr& last_link = word(w.world + collision::kListLastLinkOffsets[list]);
        word(last_link) = chain.first;
        last_link = chain.last_link;
    }
    return true;
}

}  // namespace game::split
