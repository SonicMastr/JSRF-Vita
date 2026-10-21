// The member host, its members and the anchor table (game/src/objects/members.cpp, spec M20): 0x000C39E0, 0x000C3A20,
// 0x000C3A60, 0x000C3BE0, 0x000C2480, 0x000C2AA0, 0x000C2560, 0x000C30C0, 0x000C3350 and 0x000C33C0. The virtual calls
// reach a recording fake (objects_fixture.h): checked are the calls, their order and arguments, the fields read after a
// call and before it, and the effects on the object.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "math/math.h"
#include "objects_fixture.h"

namespace ob = game::objects;
namespace g = game::guest;
using F = test_support::ObjectsFixture;

namespace {

constexpr uint32_t kMemberVtable = 1;   // the fixture's vtable number of members: slot s is 0x00E01000 + s

// A host with members of the given depths chained in order; each has vtable 1.
struct Chain {
    xmem::GuestAddr host;
    xmem::GuestAddr members[8];
    uint32_t count = 0;
};

Chain make_chain(F& f, std::initializer_list<float> depths) {
    Chain c;
    c.host = F::object_address(0);
    ob::MemberHost& host = f.at<ob::MemberHost>(c.host);
    ob::HostedMember* previous = nullptr;
    for (float depth : depths) {
        const xmem::GuestAddr address = F::object_address(1 + c.count);
        f.make_object(address, kMemberVtable);
        ob::HostedMember& m = f.at<ob::HostedMember>(address);
        m.depth = depth;
        c.members[c.count++] = address;
        if (previous) previous->next = xmem::GuestPtr<ob::HostedMember>::at(address);
        else host.first_member = xmem::GuestPtr<ob::HostedMember>::at(address);
        previous = &m;
    }
    return c;
}

}  // namespace

TEST_CASE("member host update: members under depth 400 are updated through slot +0x28, the next read after the call") {
    F f;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const Chain c = make_chain(f, {100.0f, 10.0f, nan, 399.99f, 50.0f});
    // The first member's update unlinks the second (depth 10, which would be updated) and the third: the walk goes on to
    // the fourth, which is its next after the call (MOV ESI,[ESI+0xC8] comes after CALL [EAX+0x28]).
    f.on_call = [&](const F::Made& m) {
        if (m.ecx == c.members[0]) f.at<ob::HostedMember>(c.members[0]).next = xmem::GuestPtr<ob::HostedMember>::at(c.members[3]);
        return g::Returned{};
    };
    ob::update_members(&f.at<ob::MemberHost>(c.host));
    REQUIRE(f.calls.size() == 3);
    CHECK(f.calls[0].target == F::slot_target(kMemberVtable, 0x28));
    CHECK(f.calls[0].ecx == c.members[0]);
    CHECK(f.calls[0].convention == g::Convention::Fastcall);   // a method with no stack argument
    CHECK(f.calls[0].args.empty());
    CHECK(f.calls[1].ecx == c.members[3]);   // 399.99 is below 400
    CHECK(f.calls[2].ecx == c.members[4]);
}

TEST_CASE("member host update: 400 itself and NaN are not updated, and an empty host does nothing") {
    F f;
    const Chain c = make_chain(f, {400.0f, std::numeric_limits<float>::quiet_NaN()});
    ob::update_members(&f.at<ob::MemberHost>(c.host));
    CHECK(f.calls.empty());
    f.at<ob::MemberHost>(c.host).first_member = nullptr;
    ob::update_members(&f.at<ob::MemberHost>(c.host));
    CHECK(f.calls.empty());
}

TEST_CASE("member host late update: depth at most 400, flag 1 set, flag 2 clear, slot +0x2C") {
    F f;
    const Chain c = make_chain(f, {400.0f, 401.0f, 10.0f, 10.0f, 10.0f, std::numeric_limits<float>::quiet_NaN()});
    f.at<ob::HostedMember>(c.members[0]).flags = 1;         // 400 is at most 400: called
    f.at<ob::HostedMember>(c.members[1]).flags = 1;         // 401: not
    f.at<ob::HostedMember>(c.members[2]).flags = 3;         // hidden: not
    f.at<ob::HostedMember>(c.members[3]).flags = 0;         // not visible: not
    f.at<ob::HostedMember>(c.members[4]).flags = 0x101;     // only the low bits count in the tests of the low byte
    f.at<ob::HostedMember>(c.members[5]).flags = 1;         // NaN: not
    ob::late_update_members(&f.at<ob::MemberHost>(c.host));
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == F::slot_target(kMemberVtable, 0x2C));
    CHECK(f.calls[0].ecx == c.members[0]);
    CHECK(f.calls[1].ecx == c.members[4]);
}

TEST_CASE("member host draw: pass 7 stores 20.0 and draws nothing") {
    F f;
    const Chain c = make_chain(f, {1.0f});
    ob::draw_members(&f.at<ob::MemberHost>(c.host), 7);
    CHECK(f.at<ob::MemberHost>(c.host).value_0x10 == 0x41A00000u);
    CHECK(f.calls.empty());
}

TEST_CASE("member host draw: three passes, each draw inside a matrix push and pop, and the device states between") {
    F f;
    const Chain c = make_chain(f, {10.0f, 10.0f, 10.0f, 60.0f});
    f.at<ob::HostedMember>(c.members[0]).pass_kind = 2;
    f.at<ob::HostedMember>(c.members[1]).pass_kind = 2;
    f.at<ob::HostedMember>(c.members[1]).flags = 2;   // hidden: no second or third pass
    f.at<ob::HostedMember>(c.members[2]).pass_kind = 1;
    f.at<ob::HostedMember>(c.members[3]).pass_kind = 2;   // depth 60: the second pass but not the third
    f.load_identity();
    const xmem::GuestAddr before = f.at<uint32_t>(F::kCell);
    ob::draw_members(&f.at<ob::MemberHost>(c.host), 1);
    CHECK(f.at<uint32_t>(F::kCell) == before);   // every push was popped

    const xmem::GuestAddr slot128 = 0x00D00000 + 0x128;
    // First pass: slot +0x30 of all four, inside a push (the cell is one matrix further).
    REQUIRE(f.calls.size() == 4 + 1 + 2 + 1 + 1);
    for (int i = 0; i < 4; ++i) {
        CHECK(f.calls[i].target == F::slot_target(kMemberVtable, 0x30));
        CHECK(f.calls[i].ecx == c.members[i]);
        CHECK(f.calls[i].cell == before + 0x40);
    }
    // The device: stdcall(device, 0x306, 0); then the second pass: members 0 and 3, slot +0x38.
    CHECK(f.calls[4].target == slot128);
    CHECK(f.calls[4].convention == g::Convention::Stdcall);
    CHECK(f.calls[4].args == std::vector<uint32_t>{F::kDevice, 0x306, 0});
    CHECK(f.calls[5].target == F::slot_target(kMemberVtable, 0x38));
    CHECK(f.calls[5].ecx == c.members[0]);
    CHECK(f.calls[5].cell == before + 0x40);
    CHECK(f.calls[6].ecx == c.members[3]);
    // The device again (0x302, 0x303), then the third pass: member 0 only (depth at most 50), slot +0x3C.
    CHECK(f.calls[7].target == slot128);
    CHECK(f.calls[7].args == std::vector<uint32_t>{F::kDevice, 0x302, 0x303});
    CHECK(f.calls[8].target == F::slot_target(kMemberVtable, 0x3C));
    CHECK(f.calls[8].ecx == c.members[0]);
}

TEST_CASE("member host draw: the second pass starts at the first member read before the device call, the third after") {
    F f;
    const Chain c = make_chain(f, {10.0f, 10.0f});
    f.at<ob::HostedMember>(c.members[0]).pass_kind = 2;
    f.at<ob::HostedMember>(c.members[1]).pass_kind = 2;
    f.load_identity();
    ob::MemberHost& host = f.at<ob::MemberHost>(c.host);
    int devices = 0;
    f.on_call = [&](const F::Made& m) {
        if (m.target == 0x00D00000 + 0x128) {
            ++devices;
            // After the first device call the host loses its members; after the second it has only the second.
            host.first_member = devices == 1 ? xmem::GuestPtr<ob::HostedMember>()
                                             : xmem::GuestPtr<ob::HostedMember>::at(c.members[1]);
        }
        return g::Returned{};
    };
    ob::draw_members(&host, 1);
    std::vector<xmem::GuestAddr> second, third;
    for (const F::Made& m : f.calls) {
        if (m.target == 0x00D00000 + 0x128) continue;   // the device's calls between the members' are not this test's
        if (m.target == F::slot_target(kMemberVtable, 0x38)) second.push_back(m.ecx);
        else if (m.target == F::slot_target(kMemberVtable, 0x3C)) third.push_back(m.ecx);
    }
    CHECK(second == std::vector<xmem::GuestAddr>{c.members[0], c.members[1]});   // the list read before the call
    CHECK(third == std::vector<xmem::GuestAddr>{c.members[1]});                  // read again after the second call
}

TEST_CASE("anchor table: ids 0x2C.. are gathered, a missing task still takes its slot, at most four") {
    F f;
    ob::AnchorTable& table = f.at<ob::AnchorTable>(F::object_address(0));
    table.count = 99;
    // Tasks 0x2C and 0x2E exist; 0x2D and 0x2F do not.
    for (int32_t id : {0x2C, 0x2E}) {
        const xmem::GuestAddr address = F::task_address(uint32_t(id));
        ob::AnchorSource& source = f.at<ob::AnchorSource>(address);
        source.position = {float(id), 2.0f, 3.0f};
        source.range_bits = 0x40800000u + uint32_t(id);
        source.angles[0] = source.angles[1] = source.angles[2] = 0;
        f.manager().tasks[id] = xmem::GuestPtr<game::task::Task>::at(address);
    }
    table.position[1] = {-1.0f, -1.0f, -1.0f};   // the missing task's slot is left as it was
    table.range_bits[1] = 0x12345678;
    f.load_identity();
    const xmem::GuestAddr cell_before = f.at<uint32_t>(F::kCell);
    ob::gather_anchors(&table);
    CHECK(table.count == 4);
    CHECK(table.position[0].x == 44.0f);
    CHECK(table.position[0].y == 2.0f);
    CHECK(table.range_bits[0] == 0x4080002Cu);
    CHECK(table.position[1].x == -1.0f);
    CHECK(table.range_bits[1] == 0x12345678u);
    CHECK(table.position[2].x == 46.0f);
    CHECK(table.range_bits[2] == 0x4080002Eu);
    // With no rotation the direction is (0, 0, 1) through the identity.
    CHECK(table.direction[0].direction.x == 0.0f);
    CHECK(table.direction[0].direction.y == 0.0f);
    CHECK(table.direction[0].direction.z == 1.0f);
    CHECK(f.at<uint32_t>(F::kCell) == cell_before);   // pushed and popped
}

TEST_CASE("anchor table: the rotations are applied about x, then z, then y, and the angles are copied") {
    F f;
    ob::AnchorTable& table = f.at<ob::AnchorTable>(F::object_address(0));
    const xmem::GuestAddr address = F::task_address(0x2C);
    ob::AnchorSource& source = f.at<ob::AnchorSource>(address);
    source.angles[0] = 0x1000;   // x: sin 0.6, cos 0.8
    source.angles[1] = 0x2000;   // y: sin 1, cos 0
    source.angles[2] = 0;
    f.set_angle(0x1000, 0.6f, 0.8f);
    f.set_angle(0x2000, 1.0f, 0.0f);
    f.manager().tasks[0x2C] = xmem::GuestPtr<game::task::Task>::at(address);
    ob::gather_anchors(&table);
    // After rotate_x the third row is (0, -0.6, 0.8) and the first (1, 0, 0); rotate_y (row2 = c*row2 + s*row0) makes the
    // third row the first: the direction is (1, 0, 0). Rotating y before x would give (0.8, -0.6, 0).
    CHECK(table.direction[0].direction.x == doctest::Approx(1.0f));
    CHECK(std::fabs(table.direction[0].direction.y) < 1e-6f);
    CHECK(std::fabs(table.direction[0].direction.z) < 1e-6f);
    CHECK(table.angles[0][0] == 0x1000);
    CHECK(table.angles[0][1] == 0x2000);
    CHECK(table.angles[0][2] == 0);
}

namespace {

// A table of anchors for the members' tests, with the global pointing at it.
ob::AnchorTable& make_table(F& f, std::initializer_list<game::Vector3> positions) {
    constexpr xmem::GuestAddr kTable = 0x002B8000;
    f.at<uint32_t>(ob::kAnchorTablePointer) = kTable;
    ob::AnchorTable& table = f.at<ob::AnchorTable>(kTable);
    table.count = uint32_t(positions.size());
    uint32_t i = 0;
    for (const game::Vector3& p : positions) table.position[i++] = p;
    return table;
}

}  // namespace

TEST_CASE("member update: the nearest anchor, the state's slot called as a fastcall of the member, flag 0x10 cleared") {
    F f;
    ob::AnchorTable& table = make_table(f, {{0, 0, 3}, {4, 0, 0}, {0, 0, 3}});
    (void)table;
    const xmem::GuestAddr address = F::object_address(1);
    f.make_object(address, kMemberVtable);
    ob::HostedMember& m = f.at<ob::HostedMember>(address);
    m.position = {0, 0, 0};
    m.state = 3;
    m.value_0x20 = 0xCAFE;
    m.flags = 0x13;
    m.nearest_anchor_distance = 7.0f;
    f.on_call = [&](const F::Made&) {
        m.flags |= 0x10;   // the method sets the bit; the update clears it after the call
        return g::Returned{};
    };
    ob::update_member(&m);
    CHECK(m.nearest_anchor_distance == 3.0f);   // the first of the two equal distances stays (strictly below)
    CHECK(m.nearest_anchor == 0);
    CHECK(m.copied_value_0x40 == 0xCAFE);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == F::slot_target(kMemberVtable, 3 * 4));
    CHECK(f.calls[0].convention == g::Convention::Fastcall);
    CHECK(f.calls[0].ecx == address);
    CHECK(m.flags == 0x03);
}

TEST_CASE("member update: no anchors leave 1000.0 and index 0; states 5 and 6 keep +0x40; a state past 8 reads the table") {
    F f;
    make_table(f, {});
    const xmem::GuestAddr address = F::object_address(1);
    f.make_object(address, kMemberVtable);
    ob::HostedMember& m = f.at<ob::HostedMember>(address);
    m.value_0x20 = 0x1111;
    m.copied_value_0x40 = 0x2222;
    m.nearest_anchor = 9;
    m.state = 5;
    ob::update_member(&m);
    CHECK(m.nearest_anchor_distance == 1000.0f);
    CHECK(m.nearest_anchor == 0);
    CHECK(m.copied_value_0x40 == 0x2222);
    m.state = 6;
    ob::update_member(&m);
    CHECK(m.copied_value_0x40 == 0x2222);
    m.state = 8;
    ob::update_member(&m);
    CHECK(m.copied_value_0x40 == 0x1111);
    CHECK(f.calls[2].target == F::slot_target(kMemberVtable, 8 * 4));
    // A state past the thunks' eight reads the table's dword: 0x00215E50 + 9 * 4.
    f.at<uint32_t>(0x00215E50 + 9 * 4) = 0x00ABCDE0;
    m.state = 9;
    ob::update_member(&m);
    CHECK(f.calls[3].target == 0x00ABCDE0);
    CHECK(f.calls[3].ecx == address);
}

TEST_CASE("member faces anchor: no range, near, far, and behind return 0 or 1 as the original's tests do") {
    F f;
    ob::AnchorTable& table = make_table(f, {{0, 0, 0}});
    table.direction[0].direction = {0, 0, 1};
    const xmem::GuestAddr address = F::object_address(1);
    f.make_object(address, kMemberVtable);
    ob::HostedMember& m = f.at<ob::HostedMember>(address);
    m.nearest_anchor = 0;
    m.position = {0, 0, 5};
    m.nearest_anchor_distance = 5.0f;
    m.facing_bits = 0xDEADBEEF;
    // A range of 0 is not facing.
    table.range_bits[0] = 0;
    CHECK(ob::member_faces_anchor(&m) == 0);
    // A member within 12.0 of the anchor faces it whatever the rest says (the position is not even looked at).
    float range = 1.0f;
    std::memcpy(&table.range_bits[0], &range, 4);
    m.nearest_anchor_distance = 12.0f;
    CHECK(ob::member_faces_anchor(&m) == 1);
    CHECK(m.facing_bits == 0xDEADBEEF);
    m.nearest_anchor_distance = 13.0f;
    // In range (5 <= 1.0 * 30) and straight ahead: faces; the cross product of the unit offset with the direction is 0.
    CHECK(ob::member_faces_anchor(&m) == 1);
    CHECK(m.facing_bits == 0);   // (0, 0, 1) x (0, 0, 1): y is +0
    // Beyond the range scaled by 30: not facing, +0x5C untouched.
    m.facing_bits = 0xDEADBEEF;
    m.position = {0, 0, 31};
    CHECK(ob::member_faces_anchor(&m) == 0);
    // Behind the anchor's direction (dot below 0.866): not facing.
    m.position = {5, 0, 0};
    CHECK(ob::member_faces_anchor(&m) == 0);
    CHECK(m.facing_bits == 0xDEADBEEF);
    // Ahead and to the side: the offset (1, 0, 3) normalised is (0.316, 0, 0.949); its cross with (0, 0, 1) is
    // (0, -0.316, 0): +0x5C holds that y.
    m.position = {1, 0, 3};
    CHECK(ob::member_faces_anchor(&m) == 1);
    float y;
    std::memcpy(&y, &m.facing_bits, 4);
    CHECK(y == doctest::Approx(-0.316f).epsilon(0.002));
}

TEST_CASE("member draw: appearance kinds 0x10-0x15 draw nothing; others translate to the member and call the anchor's object") {
    F f;
    ob::AnchorTable& table = make_table(f, {});
    f.load_identity();
    const xmem::GuestAddr scene = F::object_address(5);
    const xmem::GuestAddr near_object = F::object_address(6);
    const xmem::GuestAddr far_object = F::object_address(7);
    f.make_object(near_object, 2);
    f.make_object(far_object, 3);
    f.at<uint32_t>(scene + 0x9C) = near_object;
    f.at<uint32_t>(scene + 0xC0) = far_object;
    table.scene_object = scene;
    table.facing_angle = 0;

    const xmem::GuestAddr record = F::object_address(8);
    const xmem::GuestAddr address = F::object_address(1);
    f.make_object(address, kMemberVtable);
    ob::HostedMember& m = f.at<ob::HostedMember>(address);
    m.appearance = record;
    m.position = {1.0f, 2.0f, 3.0f};
    for (uint8_t kind : {uint8_t(0x10), uint8_t(0x12), uint8_t(0x15)}) {
        f.at<uint8_t>(record + 1) = kind;
        ob::draw_member(&m);
        CHECK(f.calls.empty());
    }
    f.at<uint8_t>(record + 1) = 0x0F;
    m.distance_class = 0x27;
    ob::draw_member(&m);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == F::slot_target(2, 0x14));
    CHECK(f.calls[0].convention == g::Convention::Thiscall);
    CHECK(f.calls[0].ecx == near_object);
    CHECK(f.calls[0].args == std::vector<uint32_t>{0, 0});
    // The translation was applied to the current matrix: row 3 is (1, 2, 3).
    CHECK(f.current().m[3][0] == 1.0f);
    CHECK(f.current().m[3][1] == 2.0f);
    CHECK(f.current().m[3][2] == 3.0f);
    // Distance class 0x28 and above takes the object at +0xC0 of the scene object.
    f.at<uint8_t>(record + 1) = 0x16;
    m.distance_class = 0x28;
    ob::draw_member(&m);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[1].target == F::slot_target(3, 0x14));
    CHECK(f.calls[1].ecx == far_object);
}

TEST_CASE("member frames: stepping by 0.5, wrapping to 0 at the count; the flagged variant goes to state 0 without flag 1") {
    F f;
    make_table(f, {});
    const xmem::GuestAddr frames = F::object_address(9);
    f.at<int16_t>(frames + 2) = 4;
    const xmem::GuestAddr address = F::object_address(1);
    ob::HostedMember& m = f.at<ob::HostedMember>(address);
    m.frames = frames;
    m.frame = 3.0f;
    ob::advance_frame_wrapping(&m);
    CHECK(m.frame == 3.5f);
    ob::advance_frame_wrapping(&m);
    CHECK(m.frame == 0.0f);   // 4.0 is not below the count 4

    m.frame = 3.25f;
    m.state = 8;
    m.flags = 0;
    ob::advance_frame_when_flagged(&m);
    CHECK(m.state == 0);
    CHECK(m.frame == 3.25f);
    m.flags = 1;
    m.state = 8;
    ob::advance_frame_when_flagged(&m);
    CHECK(m.state == 8);
    CHECK(m.frame == 3.75f);
    ob::advance_frame_when_flagged(&m);
    CHECK(m.frame == 0.0f);
    // A negative count (int16) is below any frame: the frame is set to 0 whatever it was.
    f.at<int16_t>(frames + 2) = -3;
    m.frame = 1.5f;
    ob::advance_frame_wrapping(&m);
    CHECK(m.frame == 0.0f);
}

TEST_CASE("member frames to the end: steps until count - 1 is not above the frame, then takes the next frames record") {
    F f;
    ob::AnchorTable& table = make_table(f, {});
    const xmem::GuestAddr frames = F::object_address(9);
    const xmem::GuestAddr next_frames = F::object_address(10);
    const xmem::GuestAddr holder = F::object_address(11);
    f.at<int16_t>(frames + 2) = 3;   // the last frame is 2.0
    f.at<uint32_t>(holder + 8) = next_frames;
    table.next_frames_holder = holder;
    const xmem::GuestAddr address = F::object_address(1);
    ob::HostedMember& m = f.at<ob::HostedMember>(address);
    m.frames = frames;
    m.flags = 1;
    m.state = 7;
    m.frame = 1.0f;
    ob::advance_frame_to_end(&m);
    CHECK(m.frame == 1.5f);
    CHECK(m.state == 7);
    ob::advance_frame_to_end(&m);   // 2.0 > 1.5: steps
    CHECK(m.frame == 2.0f);
    ob::advance_frame_to_end(&m);   // 2.0 > 2.0 is false: switches
    CHECK(m.frames == next_frames);
    CHECK(m.frame == 0.0f);
    CHECK(m.state == 8);
    // Without flag 1 the state goes to 0 and nothing else changes.
    m.flags = 0;
    m.state = 7;
    m.frame = 1.0f;
    m.frames = frames;
    ob::advance_frame_to_end(&m);
    CHECK(m.state == 0);
    CHECK(m.frame == 1.0f);
    CHECK(m.frames == frames);
}
