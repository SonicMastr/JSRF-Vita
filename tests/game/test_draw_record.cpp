// The render record's draw (0x00159650, slot +0x58 of the class whose vtable is at 0x001E1640; spec M20-D2's first
// row on the guest-call registry): every call it makes is a virtual call, so a fake service records them. Checked: the
// calls, their order and arguments; that the record's fields are read after the device call and before the object's;
// and that the result is the last call's EAX.
#include <doctest/doctest.h>

#include <cstdint>
#include <functional>
#include <vector>

#include "draw/draw.h"
#include "game/guest.h"
#include "guest_memory.h"

namespace dr = game::draw;
namespace g = game::guest;

namespace {

constexpr xmem::GuestAddr kDevicePointer = 0x00265110;   // dr::kRenderDevice
constexpr xmem::GuestAddr kDevice = 0x02000100;
constexpr xmem::GuestAddr kDeviceVtable = 0x02000800;
constexpr xmem::GuestAddr kObject = 0x02000200;
constexpr xmem::GuestAddr kObjectVtable = 0x02000900;
constexpr xmem::GuestAddr kOtherObject = 0x02000300;
constexpr xmem::GuestAddr kRecord = 0x02000400;

struct Made {
    xmem::GuestAddr target;
    g::Convention convention;
    std::vector<uint32_t> args;
};

struct Fixture : test_support::GuestMemory {
    std::vector<Made> calls;
    std::function<void(const Made&)> on_call;   // runs inside a call, before it returns

    Fixture() : GuestMemory(0x00265000, 0x02001000) {
        at<uint32_t>(kDevicePointer) = kDevice;
        at<uint32_t>(kDevice) = kDeviceVtable;
        at<uint32_t>(kObject) = kObjectVtable;
        at<uint32_t>(kOtherObject) = kObjectVtable;
        // Each slot holds a distinct fake target: its own address plus the slot.
        for (uint32_t slot = 0; slot < 0x80; slot += 4) {
            at<uint32_t>(kDeviceVtable + slot) = 0x00D00000 + slot;
            at<uint32_t>(kObjectVtable + slot) = 0x00E00000 + slot;
        }
        at<uint32_t>(kRecord) = kObject;
        at<uint32_t>(kRecord + 0x10) = 0;
        g_fixture = this;
        g::set_services(&kServices);
    }
    ~Fixture() {
        g::set_services(nullptr);
        g_fixture = nullptr;
    }

    static Fixture* g_fixture;
    static g::Returned record(const g::Call& call) {
        Made m{call.target, call.convention, std::vector<uint32_t>(call.args, call.args + call.count)};
        g_fixture->calls.push_back(m);
        if (g_fixture->on_call) g_fixture->on_call(m);
        return g::Returned{0x1000u + uint32_t(g_fixture->calls.size()), 0, 0};
    }
    static constexpr g::Services kServices{&record};
};
Fixture* Fixture::g_fixture = nullptr;

}  // namespace

TEST_CASE("draw record: the device call, then the object's +0x24, +0x20 and +0x3C, the last one's EAX returned") {
    Fixture f;
    const uint32_t result = dr::draw_record(0x02000F00, kRecord, 0x11, 0x22);
    REQUIRE(f.calls.size() == 4);
    CHECK(f.calls[0].target == 0x00D00000 + 0x6C);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 6, 0xFFFFFFFFu});
    CHECK(f.calls[1].target == 0x00E00000 + 0x24);
    CHECK(f.calls[1].args == std::vector<uint32_t>{kObject});
    CHECK(f.calls[2].target == 0x00E00000 + 0x20);
    CHECK(f.calls[2].args == std::vector<uint32_t>{kObject, 0});
    CHECK(f.calls[3].target == 0x00E00000 + 0x3C);
    CHECK(f.calls[3].args == std::vector<uint32_t>{kObject, 0x11, 0x22});
    for (const Made& m : f.calls) CHECK(m.convention == g::Convention::Stdcall);
    CHECK(result == 0x1004u);   // the fourth call's EAX
}

TEST_CASE("draw record: bit 0 of the record's +0x10 picks +0x5C instead of +0x3C") {
    Fixture f;
    f.at<uint32_t>(kRecord + 0x10) = 0xFFFFFFF1u;   // only bit 0 counts (TEST byte [eax+0x10],1)
    dr::draw_record(0x02000F00, kRecord, 7, 8);
    REQUIRE(f.calls.size() == 4);
    CHECK(f.calls[3].target == 0x00E00000 + 0x5C);
    CHECK(f.calls[3].args == std::vector<uint32_t>{kObject, 7, 8});
    f.calls.clear();
    f.at<uint32_t>(kRecord + 0x10) = 0xFEu;
    dr::draw_record(0x02000F00, kRecord, 7, 8);
    CHECK(f.calls[3].target == 0x00E00000 + 0x3C);
}

TEST_CASE("draw record: the record is read after the device call, the flag before the object's calls") {
    Fixture f;
    // The device call changes the record: the function must see the new object and flag (0x00159660 reads them after
    // the CALL at 0x0015965D).
    f.on_call = [&f](const Made& m) {
        if (m.target == 0x00D00000 + 0x6C) {
            f.at<uint32_t>(kRecord) = kOtherObject;
            f.at<uint32_t>(kRecord + 0x10) = 1;
        } else if (m.target == 0x00E00000 + 0x24) {
            f.at<uint32_t>(kRecord + 0x10) = 0;   // too late: 0x00159664 tested it before this call
        }
    };
    dr::draw_record(0x02000F00, kRecord, 1, 2);
    REQUIRE(f.calls.size() == 4);
    CHECK(f.calls[1].args == std::vector<uint32_t>{kOtherObject});
    CHECK(f.calls[3].target == 0x00E00000 + 0x5C);
    CHECK(f.calls[3].args == std::vector<uint32_t>{kOtherObject, 1, 2});
}

TEST_CASE("draw record: each object call reads the vtable again, as the original's MOV reg,[ESI] before each CALL") {
    Fixture f;
    constexpr xmem::GuestAddr kNewVtable = 0x02000A00;
    for (uint32_t slot = 0; slot < 0x80; slot += 4) f.at<uint32_t>(kNewVtable + slot) = 0x00F00000 + slot;
    f.on_call = [&f](const Made& m) {
        if (m.target == 0x00E00000 + 0x24) f.at<uint32_t>(kObject) = kNewVtable;
    };
    dr::draw_record(0x02000F00, kRecord, 1, 2);
    REQUIRE(f.calls.size() == 4);
    CHECK(f.calls[2].target == 0x00F00000 + 0x20);
    CHECK(f.calls[3].target == 0x00F00000 + 0x3C);
}
