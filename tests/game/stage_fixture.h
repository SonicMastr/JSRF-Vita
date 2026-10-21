#pragma once
// Guest memory and a recording guest-call service for the stage tests (game/src/stage/). The memory holds the game's
// globals from 0x001C0000 and a matrix stack as the MMATRIX tests set it up; the stage's objects go from kObjects up.
// The service records every guest call (target, convention, ECX/EDX, stack argument dwords) and answers each with a
// scripted EAX, so a test can check the calls the stage makes and their order, and what the stage did around them.
// StageHeapFixture adds the CRT's process heap (a HeapFixture), for the functions that allocate.
#include <cstdint>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

#include "crt/malloc.h"
#include "draw/draw.h"
#include "game/guest.h"
#include "guest_memory.h"
#include "heap_fixture.h"
#include "matrix/matrix.h"
#include "xapi/heap.h"

namespace test_support {

struct RecordedCall {
    xmem::GuestAddr target = 0;
    game::guest::Convention convention = game::guest::Convention::Cdecl;
    uint32_t ecx = 0;
    uint32_t edx = 0;
    std::vector<uint32_t> args;
};

// An axis-aligned box as the six planes of a draw::Volume: a point on each face and the outward normal. A point is inside
// when (face point - point) . normal >= 0 for all six (media::point_in_volume).
inline void write_box(game::draw::Volume& v, game::Vector3 low, game::Vector3 high) {
    const game::Vector3 points[6] = {{high.x, 0, 0}, {low.x, 0, 0}, {0, high.y, 0}, {0, low.y, 0}, {0, 0, high.z}, {0, 0, low.z}};
    const game::Vector3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int i = 0; i < 6; ++i) {
        v.points[i] = points[i];
        v.normals[i] = normals[i];
    }
}

// The addresses the stage tests share.
struct StageLayout {
    static constexpr xmem::GuestAddr kCell = 0x00264C10;
    static constexpr xmem::GuestAddr kBlock = 0x00265000;     // the matrix stack's block (as the MMATRIX tests have it)
    static constexpr xmem::GuestAddr kFirst = kBlock + 0x80;
    static constexpr xmem::GuestAddr kScratchBlocks = 0x002F0000;   // where the service puts scratch blocks
    static constexpr xmem::GuestAddr kObjects = 0x00280000;   // the test's own objects, up to kScratchBlocks

    // The render device wrapper at *(0x00251D6C), its vtable, and the model objects' vtable: each slot holds a distinct
    // fake target (base + slot) so a test can tell which slot a call went through.
    static constexpr xmem::GuestAddr kWrapper = 0x00281000;
    static constexpr xmem::GuestAddr kWrapperVtable = 0x00281100;
    static constexpr xmem::GuestAddr kWrapperTarget = 0x00D00000;   // + slot
    static constexpr xmem::GuestAddr kModelVtable = 0x00281400;
    static constexpr xmem::GuestAddr kModelTarget = 0x00E00000;     // + slot
};

// The recording service. At most one is alive at a time.
class GuestCallRecorder {
  public:
    GuestCallRecorder() {
        g_current = this;
        game::guest::set_services(&kServices);
    }
    ~GuestCallRecorder() {
        game::guest::set_services(nullptr);
        g_current = nullptr;
    }
    GuestCallRecorder(const GuestCallRecorder&) = delete;
    GuestCallRecorder& operator=(const GuestCallRecorder&) = delete;

    std::vector<RecordedCall> calls;
    // Runs inside every call, before it returns; its value is the call's EAX (default: 0).
    std::function<uint32_t(const RecordedCall&)> on_call;

  private:
    static game::guest::Returned record(const game::guest::Call& call) {
        RecordedCall r;
        r.target = call.target;
        r.convention = call.convention;
        r.ecx = call.ecx;
        r.edx = call.edx;
        r.args.assign(call.args, call.args + call.count);
        g_current->calls.push_back(r);
        game::guest::Returned out;
        if (g_current->on_call) out.eax = g_current->on_call(r);
        return out;
    }
    // A scratch block (guest::Scratch): the next 16-byte aligned stretch of kScratchBlocks.
    static xmem::GuestAddr scratch_reserve(uint32_t bytes, uint32_t* cookie) {
        *cookie = g_current->scratch_used_;
        const uint32_t start = (g_current->scratch_used_ + 15) & ~15u;
        g_current->scratch_used_ = start + bytes;
        return StageLayout::kScratchBlocks + start;
    }
    static void scratch_release(uint32_t cookie) { g_current->scratch_used_ = cookie; }

    uint32_t scratch_used_ = 0;
    static inline GuestCallRecorder* g_current = nullptr;
    static constexpr game::guest::Services kServices{&record, &scratch_reserve, &scratch_release};
};

// A guest memory `Memory` (a GuestMemory or a HeapFixture) with the stage's globals and the recording service.
template <typename Memory>
class WithStage : public Memory, public GuestCallRecorder, public StageLayout {
  public:
    template <typename... Args>
    explicit WithStage(Args&&... args) : Memory(std::forward<Args>(args)...) {
        this->template at<uint32_t>(game::matrix::kCurrentCellPointer) = kCell;
        this->template at<uint32_t>(kCell) = kFirst;
        this->template at<uint32_t>(game::matrix::kScratchMatrix) = kBlock;
        this->template at<uint32_t>(0x00251D6C) = kWrapper;
        this->template at<uint32_t>(kWrapper) = kWrapperVtable;
        for (uint32_t slot = 0; slot < 0x200; slot += 4)
            this->template at<uint32_t>(kWrapperVtable + slot) = kWrapperTarget + slot;
        for (uint32_t slot = 0; slot < 0x100; slot += 4)
            this->template at<uint32_t>(kModelVtable + slot) = kModelTarget + slot;
    }

    game::matrix::Matrix& current_matrix() { return this->template at<game::matrix::Matrix>(current_matrix_address()); }
    xmem::GuestAddr current_matrix_address() { return this->template at<uint32_t>(kCell); }
};

class StageFixture : public WithStage<GuestMemory> {
  public:
    StageFixture() : WithStage<GuestMemory>(0x001C0000, 0x00300000) {}
};

// The CRT's process heap on the fake kernel (as test_crt_malloc.cpp makes it), under the stage's globals. The heap
// fixture's memory is 0x0022D000-0x00A00000; the kernel's fake hands out 0x00600000-0x00A00000.
class StageHeapFixture : public WithStage<HeapFixture> {
  public:
    static constexpr xmem::GuestAddr kProcess = 0x00600000;
    static constexpr xmem::GuestAddr kParameters = 0x00230000;

    StageHeapFixture() {
        for (uint32_t i = 0; i < 0x30; i += 4) at<uint32_t>(kParameters + i) = 0;
        at<uint32_t>(kParameters) = 0x30;
        game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters);
        at<uint32_t>(game::xapi::kProcessHeap) = kProcess;
        kernel.calls.clear();
    }
};

}  // namespace test_support
