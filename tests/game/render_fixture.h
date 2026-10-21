#pragma once
// The render library's tests (spec M20): guest memory over the renderer's globals (0x00190000-0x00290000: D3D's index
// data shadow, the library's own tables and statistics, the render device pointer at 0x00265110), and a fake
// game::guest service that records every call the code under test makes (virtual calls and XDK calls alike) and
// answers them from a script. The pilot test test_draw_record.cpp is the model.
#include <doctest/doctest.h>

#include <cstdint>
#include <functional>
#include <vector>

#include "game/guest.h"
#include "guest_memory.h"

namespace render_test {

namespace g = game::guest;

struct Made {
    xmem::GuestAddr target;
    g::Convention convention;
    uint32_t ecx;
    uint32_t edx;
    std::vector<uint32_t> args;
};

// Guest addresses the tests use, all inside the fixture's memory.
constexpr xmem::GuestAddr kDevicePointer = 0x00265110;
constexpr xmem::GuestAddr kDevice = 0x00270000;
constexpr xmem::GuestAddr kDeviceVtable = 0x00270400;
constexpr xmem::GuestAddr kStatistics = 0x00270800;
constexpr xmem::GuestAddr kObject = 0x00271000;
constexpr xmem::GuestAddr kObjectVtable = 0x00271800;
constexpr xmem::GuestAddr kOther = 0x00272000;
constexpr xmem::GuestAddr kOtherVtable = 0x00272800;
constexpr xmem::GuestAddr kScratch = 0x00273000;

// The fake target of virtual slot `slot` of a vtable whose objects are numbered `base`: the call's target is recognisable.
constexpr xmem::GuestAddr slot_target(xmem::GuestAddr base, uint32_t slot) {
    return base + slot;
}
constexpr xmem::GuestAddr kDeviceSlots = 0x00D00000;   // slot_target(kDeviceSlots, 0x6C) is the device's slot 0x6C
constexpr xmem::GuestAddr kObjectSlots = 0x00E00000;
constexpr xmem::GuestAddr kOtherSlots = 0x00F00000;

struct Fixture : test_support::GuestMemory {
    std::vector<Made> calls;
    // Answers a call: the EAX it returns. The default returns 0x1000 + the number of calls made so far.
    std::function<uint32_t(const Made&)> respond;
    // Runs inside a call, before it returns.
    std::function<void(const Made&)> on_call;

    Fixture() : GuestMemory(0x00190000, 0x00290000) {
        at<uint32_t>(kDevicePointer) = kDevice;
        at<uint32_t>(kDevice) = kDeviceVtable;
        at<uint32_t>(0x002650EC) = kStatistics;   // the statistics pointer
        at<uint32_t>(kObject) = kObjectVtable;
        at<uint32_t>(kOther) = kOtherVtable;
        for (uint32_t slot = 0; slot < 0x200; slot += 4) {
            at<uint32_t>(kDeviceVtable + slot) = slot_target(kDeviceSlots, slot);
            at<uint32_t>(kObjectVtable + slot) = slot_target(kObjectSlots, slot);
            at<uint32_t>(kOtherVtable + slot) = slot_target(kOtherSlots, slot);
        }
        current = this;
        g::set_services(&kServices);
    }
    ~Fixture() {
        g::set_services(nullptr);
        current = nullptr;
    }

    // The calls whose target is `target`.
    std::vector<const Made*> calls_to(xmem::GuestAddr target) const {
        std::vector<const Made*> out;
        for (const Made& m : calls) {
            if (m.target == target) out.push_back(&m);
        }
        return out;
    }

    static inline Fixture* current = nullptr;
    static g::Returned record(const g::Call& call) {
        Made m{call.target, call.convention, call.ecx, call.edx,
               std::vector<uint32_t>(call.args, call.args + call.count)};
        current->calls.push_back(m);
        if (current->on_call) current->on_call(m);
        const uint32_t eax = current->respond ? current->respond(m) : 0x1000u + uint32_t(current->calls.size());
        return g::Returned{eax, 0, 0};
    }
    static constexpr g::Services kServices{&record};
};
}  // namespace render_test
