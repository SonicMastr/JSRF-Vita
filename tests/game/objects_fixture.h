#pragma once
// Guest memory and a recording guest-call service for the object classes' tests (game/src/objects/, spec M20): the
// matrix stack as 0x001BB690 leaves it (cell 0x00264C10, block 0x00265000, an angle table at 0x00266000), the task
// manager (0x0022FCE0 -> 0x00280000, tasks 0x100 apart from 0x00290000), room for objects from 0x002B0000, and a fake
// guest service that records every call (target, convention, ECX, EDX, arguments, and the matrix stack's current cell)
// and gives scratch blocks from 0x002BF000 down. A test makes the callee's effect with `on_call`.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

#include "game/guest.h"
#include "guest_memory.h"
#include "matrix/matrix.h"
#include "objects/objects.h"
#include "task/task.h"

namespace test_support {

class ObjectsFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kCell = 0x00264C10;
    static constexpr xmem::GuestAddr kBlock = 0x00265000;
    static constexpr xmem::GuestAddr kFirst = kBlock + 0x80;
    static constexpr xmem::GuestAddr kTable = 0x00266000;
    static constexpr xmem::GuestAddr kManager = 0x00280000;
    static constexpr xmem::GuestAddr kTasks = 0x00290000;
    static constexpr xmem::GuestAddr kObjects = 0x002B0000;   // objects of the tests, 0x400 apart
    static constexpr xmem::GuestAddr kVtables = 0x002A0000;   // vtables of the tests, 0x100 apart
    static constexpr xmem::GuestAddr kScratchTop = 0x002BF000;
    static constexpr xmem::GuestAddr kDevice = 0x002A8000;    // the render device wrapper's object
    static constexpr xmem::GuestAddr kDeviceVtable = 0x002A8100;

    struct Made {
        xmem::GuestAddr target;
        game::guest::Convention convention;
        uint32_t ecx, edx;
        std::vector<uint32_t> args;
        xmem::GuestAddr cell;   // the matrix stack's current matrix when the call was made
    };

    std::vector<Made> calls;
    std::function<game::guest::Returned(const Made&)> on_call;   // makes a callee's effect; the default returns 0

    ObjectsFixture() : GuestMemory(0x001C0000, 0x002C0000) {
        at<uint32_t>(game::matrix::kCurrentCellPointer) = kCell;
        at<uint32_t>(kCell) = kFirst;
        at<uint32_t>(game::matrix::kScratchMatrix) = kBlock;
        at<uint32_t>(game::matrix::kAngleTable) = kTable;
        at<uint32_t>(game::task::kManagerPointer) = kManager;
        for (game::task::RunList& list : manager().run_lists) list.last_link = xmem::guest(&list.first);
        at<uint32_t>(game::objects::kRenderDeviceWrapper) = kDevice;
        at<uint32_t>(kDevice) = kDeviceVtable;
        make_vtable(kDeviceVtable, 0x00D00000);
        set_angle(0, 0.0f, 1.0f);
        constants();
        g_fixture = this;
        scratch_top_ = kScratchTop;
        game::guest::set_services(&kServices);
    }
    ~ObjectsFixture() {
        game::guest::set_services(nullptr);
        g_fixture = nullptr;
    }

    // The XBE's constants the object code reads.
    void constants() {
        at<float>(0x001CA43C) = 400.0f;
        at<float>(0x001CA6C0) = 500.0f;
        at<float>(0x001CCA24) = 50.0f;
        at<float>(0x001C4550) = 0.5f;
        at<float>(0x001C4578) = 1.0f;
        at<float>(0x001C4558) = 4294967296.0f;
        at<float>(0x001CCEB0) = 12.0f;
        at<double>(0x001CDCA8) = 30.0;
        at<float>(0x001CD03C) = 0.866f;
        at<double>(0x001CD8C0) = 3.5;
        at<float>(0x001CA81C) = 10.0f;
        at<float>(0x001CD728) = -182.04444885253906f;
        at<float>(0x001CB088) = 0.001f;
        at<float>(0x00215DE4) = 1.0f;   // the vector at 0x00215DDC is (0, 0, 1)
    }

    game::task::TaskManager& manager() { return at<game::task::TaskManager>(kManager); }
    static xmem::GuestAddr task_address(uint32_t n) { return kTasks + n * 0x1000; }
    static xmem::GuestAddr object_address(uint32_t n) { return kObjects + n * 0x400; }

    // The table entry a binary angle selects ((angle >> 4) & 0xFFF): (sin, cos).
    void set_angle(int32_t angle, float sin, float cos) {
        const xmem::GuestAddr entry = kTable + ((uint32_t(angle) >> 4) & 0xFFF) * 8;
        at<float>(entry) = sin;
        at<float>(entry + 4) = cos;
    }
    game::matrix::Matrix& current() { return at<game::matrix::Matrix>(at<uint32_t>(kCell)); }
    void load_identity() {
        game::matrix::Matrix& m = current();
        std::memset(&m, 0, sizeof m);
        for (int i = 0; i < 4; ++i) m.m[i][i] = 1.0f;
    }

    // A vtable at `address` whose slot at byte offset `s` holds `base + s`: a distinct fake target for each slot.
    void make_vtable(xmem::GuestAddr address, xmem::GuestAddr base) {
        for (uint32_t s = 0; s < 0x140; s += 4) at<uint32_t>(address + s) = base + s;
    }
    // An object of the test at `address` with vtable number `n` (targets 0x00E00000 + n * 0x1000 + slot).
    void make_object(xmem::GuestAddr address, uint32_t n) {
        const xmem::GuestAddr vtable = kVtables + n * 0x200;
        make_vtable(vtable, 0x00E00000 + n * 0x1000);
        at<uint32_t>(address) = vtable;
    }
    static xmem::GuestAddr slot_target(uint32_t n, uint32_t slot) { return 0x00E00000 + n * 0x1000 + slot; }

    static ObjectsFixture* g_fixture;

  private:
    xmem::GuestAddr scratch_top_ = 0;

    static game::guest::Returned record(const game::guest::Call& call) {
        ObjectsFixture& f = *g_fixture;
        Made m{call.target, call.convention, call.ecx, call.edx,
               std::vector<uint32_t>(call.args, call.args + call.count), f.at<uint32_t>(kCell)};
        f.calls.push_back(m);
        return f.on_call ? f.on_call(m) : game::guest::Returned{};
    }
    static xmem::GuestAddr reserve(uint32_t bytes, uint32_t* cookie) {
        ObjectsFixture& f = *g_fixture;
        *cookie = f.scratch_top_;
        f.scratch_top_ = (f.scratch_top_ - bytes) & ~15u;
        return f.scratch_top_;
    }
    static void release(uint32_t cookie) { g_fixture->scratch_top_ = cookie; }
    static constexpr game::guest::Services kServices{&record, &reserve, &release};
};
inline ObjectsFixture* ObjectsFixture::g_fixture = nullptr;

}  // namespace test_support
