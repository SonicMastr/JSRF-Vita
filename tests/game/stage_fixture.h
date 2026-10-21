#pragma once
// Guest memory and a recording guest-call service for the stage tests (game/src/stage/). The memory holds the game's
// globals from 0x001C0000 and a matrix stack as the MMATRIX tests set it up; the stage's objects go from kObjects up.
// The service records every guest call (target, convention, ECX/EDX, stack argument dwords) and answers each with a
// scripted EAX, so a test can check the calls the stage makes and their order, and what the stage did around them.
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

#include "game/guest.h"
#include "guest_memory.h"
#include "matrix/matrix.h"

namespace test_support {

struct RecordedCall {
    xmem::GuestAddr target = 0;
    game::guest::Convention convention = game::guest::Convention::Cdecl;
    uint32_t ecx = 0;
    uint32_t edx = 0;
    std::vector<uint32_t> args;
};

class StageFixture : public GuestMemory {
  public:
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

    StageFixture() : GuestMemory(0x001C0000, 0x00300000) {
        at<uint32_t>(game::matrix::kCurrentCellPointer) = kCell;
        at<uint32_t>(kCell) = kFirst;
        at<uint32_t>(game::matrix::kScratchMatrix) = kBlock;
        at<uint32_t>(0x00251D6C) = kWrapper;
        at<uint32_t>(kWrapper) = kWrapperVtable;
        for (uint32_t slot = 0; slot < 0x200; slot += 4) at<uint32_t>(kWrapperVtable + slot) = kWrapperTarget + slot;
        for (uint32_t slot = 0; slot < 0x100; slot += 4) at<uint32_t>(kModelVtable + slot) = kModelTarget + slot;
        g_current = this;
        game::guest::set_services(&kServices);
    }
    ~StageFixture() {
        game::guest::set_services(nullptr);
        g_current = nullptr;
    }

    std::vector<RecordedCall> calls;
    // Runs inside every call, before it returns; its value is the call's EAX (default: 0).
    std::function<uint32_t(const RecordedCall&)> on_call;

    game::matrix::Matrix& current_matrix() { return at<game::matrix::Matrix>(at<uint32_t>(kCell)); }
    xmem::GuestAddr current_matrix_address() { return at<uint32_t>(kCell); }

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
        return kScratchBlocks + start;
    }
    static void scratch_release(uint32_t cookie) { g_current->scratch_used_ = cookie; }

    uint32_t scratch_used_ = 0;
    static inline StageFixture* g_current = nullptr;
    static constexpr game::guest::Services kServices{&record, &scratch_reserve, &scratch_release};
};

}  // namespace test_support
