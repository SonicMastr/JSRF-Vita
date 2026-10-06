#pragma once
// Guest memory for the graffiti area's second-round tests (game/src/graffiti/): everything the spots' life touches, from
// 0x001C0000 to the fake kernel's memory:
//   - the progress object (0x001EFFB0) and its stage table (0x001EFC88), which save and restore a spot's marks;
//   - the task manager's pointer (0x0022FCE0), aimed at a manager at kManager with empty run lists (as 0x00012210
//     leaves it), and room for tasks at kTasks;
//   - the registry (0x002314B0), built by its own constructor and query reset (0x0003E690, 0x0003E9A0);
//   - the matrix stack's globals (0x00264C04-0x00264C10) with a block at kMatrixBlock, as 0x001BB690 sets them up;
//   - a process heap made by create_heap at kHeap (as tests/game/media_fixture.h does), so malloc and free work as in
//     the game.
#include <cstdint>
#include <stdexcept>

#include "game/global.h"
#include "graffiti/graffiti.h"
#include "guest_memory.h"
#include "kernel_fake.h"
#include "matrix/matrix.h"
#include "progress/progress.h"
#include "task/task.h"
#include "xapi/heap.h"

namespace test_support {

class GraffitiWorldFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kManager = 0x00300000;      // the task manager (0x8840 bytes)
    static constexpr xmem::GuestAddr kTasks = 0x00310000;        // task n at kTasks + n * kTaskStride
    static constexpr xmem::GuestAddr kTaskStride = 0x2000;       // room for a chained task (0x14D0 bytes)
    static constexpr xmem::GuestAddr kMatrixBlock = 0x00340000;  // the matrix stack's block
    static constexpr xmem::GuestAddr kFirstMatrix = kMatrixBlock + 0x80;
    static constexpr xmem::GuestAddr kData = 0x00350000;         // the tests' definitions, queries and hand-made spots
    static constexpr xmem::GuestAddr kParameters = 0x00230000;   // RTL_HEAP_PARAMETERS for create_heap
    static constexpr xmem::GuestAddr kHeap = 0x00600000;
    static constexpr xmem::GuestAddr kKernelLow = 0x00600000;
    static constexpr xmem::GuestAddr kKernelHigh = 0x00A00000;

    GraffitiWorldFixture() : GuestMemory(0x001C0000, kKernelHigh), kernel(*this, kKernelLow, kKernelHigh) {
        // RtlCreateHeap's defaults, as the XBE's data holds them (tests/game/heap_fixture.h).
        at<uint32_t>(0x0022DFD4) = 0x100000;
        at<uint32_t>(0x0022DFD8) = 0x2000;
        at<uint32_t>(0x0022DFDC) = 0x10000;
        at<uint32_t>(0x0022DFE0) = 0x1000;
        at<uint32_t>(kParameters) = 0x30;
        const xmem::GuestAddr heap =
            game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters);
        if (heap != kHeap) throw std::runtime_error("GraffitiWorldFixture: the process heap is not at kHeap");
        at<uint32_t>(game::xapi::kProcessHeap) = heap;
        kernel.calls.clear();

        at<uint32_t>(game::task::kManagerPointer) = kManager;
        for (game::task::RunList& list : manager().run_lists) list.last_link = xmem::guest(&list.first);

        at<uint32_t>(game::matrix::kCurrentCellPointer) = game::matrix::kCurrentCell;
        at<uint32_t>(game::matrix::kCurrentCell) = kFirstMatrix;
        at<uint32_t>(game::matrix::kScratchMatrix) = kMatrixBlock;

        game::graffiti::construct_registry(&registry());
        game::graffiti::clear_queries(&registry());
    }

    game::graffiti::Registry& registry() { return game::global<game::graffiti::Registry>(game::graffiti::kRegistry); }
    game::progress::Progress& progress() { return game::global<game::progress::Progress>(game::progress::kProgress); }
    game::task::TaskManager& manager() { return at<game::task::TaskManager>(kManager); }
    game::matrix::Matrix& current() { return at<game::matrix::Matrix>(at<uint32_t>(game::matrix::kCurrentCell)); }

    static xmem::GuestAddr task_address(uint32_t n) { return kTasks + n * kTaskStride; }
    // Registers the memory at task_address(n) in the manager's table under `id`, as the root constructor does.
    xmem::GuestAddr register_task(uint32_t n, int32_t id) {
        manager().tasks[id] = xmem::GuestPtr<game::task::Task>::at(task_address(n));
        at<int32_t>(task_address(n) + 8) = id;
        return task_address(n);
    }

    // The stage id (major << 16 | minor) whose stage number the test sets in the table at 0x001EFC88.
    uint32_t stage_id(uint32_t major, uint32_t minor, uint32_t number) {
        at<uint32_t>(game::progress::kStageNumbers + ((major % 10) * 10 + minor % 10) * 4) = number;
        return major << 16 | minor;
    }
    uint32_t& stage_slot(uint32_t number, uint32_t slot, uint32_t half) {
        return progress().stage_slots[number][slot][half];
    }

    // Whether every block the test allocated is free again: the heap's first block is its only one, free and last.
    bool heap_empty() { return game::xapi::entry_at(kHeap + 0x680).flags == game::xapi::kEntryLastEntry; }

    // A spot made by hand at `address` with `key`, appended to its bucket and to both lists as 0x0003EE90 links it, so
    // the tests of the functions that walk the lists do not depend on make_spot.
    game::graffiti::Spot& add_spot(xmem::GuestAddr address, uint32_t key) {
        constexpr xmem::GuestAddr r = game::graffiti::kRegistry;
        at<uint32_t>(address + 0x9C) = key;
        append(r + 0x408 + (key & 0xFF) * 4, address, 0x100);   // the bucket: links at +0x100/+0x104
        append(r + 0x80C, address, 0x108);                       // the spot list: +0x108/+0x10C
        append(r + 0x814, address, 0x110);                       // the second list: +0x110/+0x114
        return at<game::graffiti::Spot>(address);
    }

    FakeKernel kernel;

  private:
    // TAILQ append: *last = element; element.prev = last; last = &element.next; element.next = 0.
    void append(xmem::GuestAddr last_link_field, xmem::GuestAddr element, uint32_t links) {
        const xmem::GuestAddr last = at<uint32_t>(last_link_field);
        at<uint32_t>(last) = element;
        at<uint32_t>(element + links) = last;
        at<uint32_t>(last_link_field) = element + links + 4;
        at<uint32_t>(element + links + 4) = 0;
    }
};

// A box [low, high] as six planes, the points first: the plane through `high` faces +x, +y, +z, the one through `low`
// faces -x, -y, -z, so 0x0004A6F0's (plane point - point) . normal is not negative inside.
inline void set_box(game::draw::Volume& volume, game::Vector3 low, game::Vector3 high) {
    volume.points[0] = high;
    volume.normals[0] = {1.0f, 0.0f, 0.0f};
    volume.points[1] = high;
    volume.normals[1] = {0.0f, 1.0f, 0.0f};
    volume.points[2] = high;
    volume.normals[2] = {0.0f, 0.0f, 1.0f};
    volume.points[3] = low;
    volume.normals[3] = {-1.0f, 0.0f, 0.0f};
    volume.points[4] = low;
    volume.normals[4] = {0.0f, -1.0f, 0.0f};
    volume.points[5] = low;
    volume.normals[5] = {0.0f, 0.0f, -1.0f};
}

}  // namespace test_support
