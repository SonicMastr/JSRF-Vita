// The object classes' record loops, tracks, peers and single functions (game/src/objects/records.cpp, tracks.cpp,
// misc.cpp, spec M20): 0x000B1290, 0x000B12D0, 0x000B5E70, 0x000B45A0, 0x000B3F40, 0x000AD340, 0x000B9B50, 0x000B9C20,
// 0x000C1300 and 0x000C1F20, on hand-worked values and a recording guest-call fake (objects_fixture.h).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "objects_fixture.h"

namespace ob = game::objects;
namespace g = game::guest;
using F = test_support::ObjectsFixture;

namespace {

constexpr xmem::GuestAddr kRecords = 0x002B4000;

uint32_t bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace

TEST_CASE("update records: the handler of each live record's type is called with the index, the count read again") {
    F f;
    const xmem::GuestAddr task = F::object_address(0);
    ob::RecordTask& t = f.at<ob::RecordTask>(task);
    t.records = kRecords;
    t.count = 4;
    f.at<uint32_t>(kRecords + 0 * ob::kRecordSize) = 1;        // live, type 0
    f.at<uint32_t>(kRecords + 0 * ob::kRecordSize + 4) = 0;
    f.at<uint32_t>(kRecords + 1 * ob::kRecordSize) = 0;        // dead: skipped whatever its type
    f.at<uint32_t>(kRecords + 1 * ob::kRecordSize + 4) = 1;
    f.at<uint32_t>(kRecords + 2 * ob::kRecordSize) = 9;        // live, type 2
    f.at<uint32_t>(kRecords + 2 * ob::kRecordSize + 4) = 2;
    f.at<uint32_t>(kRecords + 3 * ob::kRecordSize) = 9;        // live, type 1
    f.at<uint32_t>(kRecords + 3 * ob::kRecordSize + 4) = 1;
    f.at<uint32_t>(ob::kUpdateHandlers + 0) = 0x00A00000;
    f.at<uint32_t>(ob::kUpdateHandlers + 4) = 0x00A00004;
    f.at<uint32_t>(ob::kUpdateHandlers + 8) = 0x00A00008;
    f.on_call = [&](const F::Made& m) {
        if (m.args[0] == 2) t.count = 3;   // the handler of record 2 shrinks the array: record 3 is not reached
        return g::Returned{};
    };
    ob::update_records(&t);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == 0x00A00000);
    CHECK(f.calls[0].convention == g::Convention::Thiscall);
    CHECK(f.calls[0].ecx == task);
    CHECK(f.calls[0].args == std::vector<uint32_t>{0});
    CHECK(f.calls[1].target == 0x00A00008);
    CHECK(f.calls[1].args == std::vector<uint32_t>{2});
    // An empty array calls nothing.
    f.calls.clear();
    t.count = 0;
    ob::update_records(&t);
    CHECK(f.calls.empty());
}

TEST_CASE("late update records: the handlers of 0x00215D54, then the record's +0x74, +0x78 and +0x7C cleared") {
    F f;
    const xmem::GuestAddr task = F::object_address(0);
    ob::RecordTask& t = f.at<ob::RecordTask>(task);
    t.records = kRecords;
    t.count = 2;
    for (uint32_t i = 0; i < 2; ++i) {
        const xmem::GuestAddr record = kRecords + i * ob::kRecordSize;
        f.at<uint32_t>(record) = i == 0 ? 0 : 1;   // record 0 is dead
        f.at<uint32_t>(record + 4) = 1;
        for (uint32_t offset : {0x74u, 0x78u, 0x7Cu}) f.at<uint32_t>(record + offset) = 0xFFFFFFFFu;
    }
    f.at<uint32_t>(ob::kLateUpdateHandlers + 4) = 0x00B00004;
    ob::late_update_records(&t);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x00B00004);
    CHECK(f.calls[0].args == std::vector<uint32_t>{1});
    const xmem::GuestAddr live = kRecords + ob::kRecordSize;
    for (uint32_t offset : {0x74u, 0x78u, 0x7Cu}) {
        CHECK(f.at<uint32_t>(live + offset) == 0);
        CHECK(f.at<uint32_t>(kRecords + offset) == 0xFFFFFFFFu);   // the dead record is left alone
    }
}

TEST_CASE("update wide records: 0x248-byte records, the type at +0x10, the table at 0x00215D60") {
    F f;
    const xmem::GuestAddr task = F::object_address(0);
    ob::RecordTask& t = f.at<ob::RecordTask>(task);
    t.records = kRecords;
    t.count = 2;
    f.at<uint32_t>(kRecords + ob::kWideRecordSize) = 3;
    f.at<uint32_t>(kRecords + ob::kWideRecordSize + 0x10) = 3;
    f.at<uint32_t>(ob::kWideUpdateHandlers + 12) = 0x00C0000C;
    ob::update_wide_records(&t);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x00C0000C);
    CHECK(f.calls[0].args == std::vector<uint32_t>{1});
}

TEST_CASE("interpolate track: the interval and the fraction through the key table, the vector from the scene object") {
    F f;
    const xmem::GuestAddr owner = F::object_address(0);
    const xmem::GuestAddr keys = 0x002B5000;
    const xmem::GuestAddr track = 0x002B5800;
    const xmem::GuestAddr scene = F::object_address(2);
    f.make_object(scene, 4);
    // Track 1: three keys at frames 0, 10 and 30, and a length of 31 frames (the last frame is 30).
    f.at<uint32_t>(owner + ob::kKeyTablesOffset + 4) = keys;
    f.at<uint32_t>(owner + ob::kTrackObjectsOffset + 4) = scene;
    f.at<uint32_t>(owner + ob::kTracksOffset + 4) = track;
    f.at<uint32_t>(keys + 0x00) = 0;
    f.at<uint32_t>(keys + 0x10) = 10;
    f.at<uint32_t>(keys + 0x20) = 30;
    f.at<ob::KeyTrack>(track) = {3, 31};
    f.on_call = [&](const F::Made& m) {
        if (m.target == F::slot_target(4, 0x1C)) {   // fills the vector the scratch block holds
            f.at<float>(m.args[1]) = 1.5f;
            f.at<float>(m.args[1] + 4) = 2.5f;
            f.at<float>(m.args[1] + 8) = 3.5f;
        }
        return g::Returned{};
    };
    game::Vector3 out = {9, 9, 9};
    ob::interpolate_track(&f.at<ob::TrackOwner>(owner), 1, 15.0f, &out);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == F::slot_target(4, 0x14));
    CHECK(f.calls[0].convention == g::Convention::Stdcall);
    CHECK(f.calls[0].args == std::vector<uint32_t>{scene, 1});   // the interval 1: frames 10 to 30
    CHECK(f.calls[1].target == F::slot_target(4, 0x1C));
    CHECK(f.calls[1].args[0] == scene);
    CHECK(f.calls[1].args[2] == bits_of(0.25f));   // (15 - 10) / (30 - 10)
    CHECK(out.x == 1.5f);
    CHECK(out.y == 2.5f);
    CHECK(out.z == 3.5f);
}

TEST_CASE("interpolate track: a time past the last frame is clamped to length - 1, which is the last key") {
    F f;
    const xmem::GuestAddr owner = F::object_address(0);
    const xmem::GuestAddr keys = 0x002B5000;
    const xmem::GuestAddr track = 0x002B5800;
    const xmem::GuestAddr scene = F::object_address(2);
    f.make_object(scene, 4);
    f.at<uint32_t>(owner + ob::kKeyTablesOffset) = keys;
    f.at<uint32_t>(owner + ob::kTrackObjectsOffset) = scene;
    f.at<uint32_t>(owner + ob::kTracksOffset) = track;
    f.at<uint32_t>(keys + 0x00) = 0;
    f.at<uint32_t>(keys + 0x10) = 10;
    f.at<uint32_t>(keys + 0x20) = 30;   // the entry after it is all zeros: the span wraps and the fraction is 0
    f.at<ob::KeyTrack>(track) = {3, 31};
    game::Vector3 out;
    ob::interpolate_track(&f.at<ob::TrackOwner>(owner), 0, 1000.0f, &out);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].args == std::vector<uint32_t>{scene, 2});   // the last key's interval
    CHECK(f.calls[1].args[2] == 0u);                             // fraction 0 (zero over a wrapped span)
}

TEST_CASE("interpolate track: a signalling NaN in the vector's x comes out quiet, the others keep their bits") {
    F f;
    const xmem::GuestAddr owner = F::object_address(0);
    const xmem::GuestAddr keys = 0x002B5000;
    const xmem::GuestAddr track = 0x002B5800;
    const xmem::GuestAddr scene = F::object_address(2);
    f.make_object(scene, 4);
    f.at<uint32_t>(owner + ob::kKeyTablesOffset) = keys;
    f.at<uint32_t>(owner + ob::kTrackObjectsOffset) = scene;
    f.at<uint32_t>(owner + ob::kTracksOffset) = track;
    f.at<uint32_t>(keys + 0x00) = 0;
    f.at<uint32_t>(keys + 0x10) = 10;
    f.at<ob::KeyTrack>(track) = {2, 11};
    f.on_call = [&](const F::Made& m) {
        if (m.target == F::slot_target(4, 0x1C)) {
            f.at<uint32_t>(m.args[1]) = 0x7F800001u;       // a signalling NaN: FLD quiets it
            f.at<uint32_t>(m.args[1] + 4) = 0x7F800001u;   // MOV keeps it
            f.at<uint32_t>(m.args[1] + 8) = 0xFF800002u;
        }
        return g::Returned{};
    };
    game::Vector3 out;
    ob::interpolate_track(&f.at<ob::TrackOwner>(owner), 0, 5.0f, &out);
    uint32_t x, y, z;
    std::memcpy(&x, &out.x, 4);
    std::memcpy(&y, &out.y, 4);
    std::memcpy(&z, &out.z, 4);
    CHECK(x == 0x7FC00001u);
    CHECK(y == 0x7F800001u);
    CHECK(z == 0xFF800002u);
}

namespace {

// The game task `id` at task_address(id) with the given progress and reach, in the manager's table.
void add_task(F& f, int32_t id, float progress, float reach) {
    const xmem::GuestAddr address = F::task_address(uint32_t(id));
    ob::PeerTask& t = f.at<ob::PeerTask>(address);
    t.task.id = id;
    t.progress = progress;
    t.reach = reach;
    f.manager().tasks[id] = xmem::GuestPtr<game::task::Task>::at(address);
}

}  // namespace

TEST_CASE("peer outranks: a peer ahead within 3.5 times the subject's reach outranks it") {
    F f;
    ob::PeerSet& set = f.at<ob::PeerSet>(F::object_address(0));
    set.peer_ids[0] = 6;
    set.peer_ids[3] = 5;   // the subject's own id, in slot 3
    add_task(f, 5, 10.0f, 1.0f);   // the subject: reach 1.0
    add_task(f, 6, 12.0f, 0.0f);   // 2.0 ahead: within 3.5
    ob::PeerTask& subject = f.at<ob::PeerTask>(F::task_address(5));
    CHECK(ob::peer_outranks(&set, &subject) == 1);
    f.at<ob::PeerTask>(F::task_address(6)).progress = 13.5f;   // exactly 3.5 ahead: the reach is not below it
    CHECK(ob::peer_outranks(&set, &subject) == 1);
    f.at<ob::PeerTask>(F::task_address(6)).progress = 13.75f;  // 3.75 ahead: out of reach
    CHECK(ob::peer_outranks(&set, &subject) == 0);
    f.at<ob::PeerTask>(F::task_address(6)).progress = 5.0f;    // behind
    CHECK(ob::peer_outranks(&set, &subject) == 0);
}

TEST_CASE("peer outranks: at equal progress the peer in an earlier slot than the subject's outranks it") {
    F f;
    ob::PeerSet& set = f.at<ob::PeerSet>(F::object_address(0));
    add_task(f, 5, 10.0f, 1.0f);
    add_task(f, 6, 10.0f, 1.0f);
    ob::PeerTask& subject = f.at<ob::PeerTask>(F::task_address(5));
    set.peer_ids[0] = 6;
    set.peer_ids[3] = 5;
    CHECK(ob::peer_outranks(&set, &subject) == 1);   // the peer's slot 0 is before the subject's slot 3
    set.peer_ids[0] = 5;
    set.peer_ids[3] = 0;
    set.peer_ids[4] = 6;
    CHECK(ob::peer_outranks(&set, &subject) == 0);   // slot 4 is after slot 0
    // The subject is not in the set: its own slot is its address, past every slot, so an equal peer outranks it.
    set.peer_ids[0] = 0;
    CHECK(ob::peer_outranks(&set, &subject) == 1);
}

TEST_CASE("peer outranks: empty slots, missing tasks and the subject's own id are skipped; a lone subject outranks nothing") {
    F f;
    ob::PeerSet& set = f.at<ob::PeerSet>(F::object_address(0));
    add_task(f, 5, 10.0f, 1.0f);
    ob::PeerTask& subject = f.at<ob::PeerTask>(F::task_address(5));
    set.peer_ids[1] = 5;
    set.peer_ids[2] = 77;   // no such task
    CHECK(ob::peer_outranks(&set, &subject) == 0);
    set.peer_ids[0] = 0;
    CHECK(ob::peer_outranks(&set, &subject) == 0);
}

TEST_CASE("travel: the length of the move, times 10, times -182.04, truncated, is added to +0x204") {
    F f;
    ob::TravelTask& t = f.at<ob::TravelTask>(F::object_address(0));
    t.from = {1.0f, 1.0f, 1.0f};
    t.to = {4.0f, 5.0f, 1.0f};   // (3, 4, 0): length 5
    t.travelled = 100;
    ob::accumulate_travel(&t);
    // 5 * 10 = 50; 50 * -182.04444885253906 = -9102.222...; truncated -9102.
    CHECK(int32_t(t.travelled) == 100 - 9102);
    // The sum wraps as the 32-bit ADD does.
    t.travelled = 0xFFFFFFF0u;
    ob::accumulate_travel(&t);
    CHECK(t.travelled == uint32_t(0xFFFFFFF0u - 9102u));
}

TEST_CASE("find node by countdown: depth first, first child before second, one off the counter per node visited") {
    F f;
    auto node = [&](uint32_t n) { return F::object_address(n); };
    auto link = [&](uint32_t parent, uint32_t first, uint32_t second) {
        ob::TreeNode& p = f.at<ob::TreeNode>(node(parent));
        p.first = first ? xmem::GuestPtr<ob::TreeNode>::at(node(first)) : xmem::GuestPtr<ob::TreeNode>();
        p.second = second ? xmem::GuestPtr<ob::TreeNode>::at(node(second)) : xmem::GuestPtr<ob::TreeNode>();
    };
    // 1 -> (2 -> (3, 4), 5): the visit order is 1, 2, 3, 4, 5.
    link(1, 2, 5);
    link(2, 3, 4);
    const xmem::GuestAddr expected[] = {node(1), node(2), node(3), node(4), node(5)};
    for (uint32_t n = 0; n < 5; ++n) {
        uint32_t counter = n;
        CHECK(ob::find_node_by_countdown(&f.at<ob::TreeNode>(node(1)), &counter) == expected[n]);
        CHECK(counter == 0);
    }
    uint32_t counter = 7;
    CHECK(ob::find_node_by_countdown(&f.at<ob::TreeNode>(node(1)), &counter) == 0);
    CHECK(counter == 2);   // five nodes took five
}

TEST_CASE("view depth: the object's point through the current matrix, its z classified, the device asked in between") {
    F f;
    f.load_identity();
    const xmem::GuestAddr object = F::object_address(0);
    const xmem::GuestAddr node = F::object_address(1);
    const xmem::GuestAddr other = F::object_address(2);
    f.at<uint32_t>(object + 0x0C) = node;
    f.at<uint32_t>(object + 0x08) = other;
    const float point[4] = {1.0f, 2.0f, 450.0f, 1.0f};
    std::memcpy(f.at<ob::SceneNode>(node).point, point, 16);
    const float other_point[4] = {0.0f, 0.0f, 100.0f, 1.0f};
    std::memcpy(f.at<ob::SceneNode>(other).point, other_point, 16);
    float seen[4] = {};
    int answer = 1;
    f.on_call = [&](const F::Made& m) {
        std::memcpy(seen, xmem::host<float>(m.args[1]), 16);
        return g::Returned{uint32_t(answer), 0, 0};
    };
    float depth = 0;
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 1);   // 450 is between 400 and 500
    CHECK(depth == 450.0f);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x00D00000 + 0x9C);
    CHECK(f.calls[0].convention == g::Convention::Stdcall);
    CHECK(f.calls[0].args[0] == F::kDevice);
    CHECK(seen[0] == 1.0f);
    CHECK(seen[1] == 2.0f);
    CHECK(seen[2] == 450.0f);

    f.at<float>(node + 0x54 + 8) = 600.0f;
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 2);
    f.at<float>(node + 0x54 + 8) = 500.0f;   // exactly 500: |depth| and class 3
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 3);
    f.at<float>(node + 0x54 + 8) = 400.0f;   // at most 400: class 0
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 0);
    f.at<float>(node + 0x54 + 8) = -450.0f;
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 0);
    CHECK(depth == -450.0f);
    // The device refusing the point gives 3 whatever the depth.
    answer = 0;
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 3);
    // Without the node at +0xC the one at +8 is used.
    answer = 1;
    f.at<uint32_t>(object + 0x0C) = 0;
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 0);
    CHECK(depth == 100.0f);
}

TEST_CASE("view depth: a NaN depth is class 3 and stays NaN") {
    F f;
    f.load_identity();
    const xmem::GuestAddr object = F::object_address(0);
    const xmem::GuestAddr node = F::object_address(1);
    f.at<uint32_t>(object + 0x0C) = node;
    f.at<float>(node + 0x54 + 8) = std::numeric_limits<float>::quiet_NaN();
    f.on_call = [](const F::Made&) { return g::Returned{1, 0, 0}; };
    float depth = 0;
    CHECK(ob::classify_view_depth(&f.at<ob::ViewedObject>(object), &depth) == 3);
    CHECK(std::isnan(depth));
}

TEST_CASE("rotate unit vector: (0, 0, 1) turned by the angles, y then -x then z, the matrix stack popped") {
    F f;
    f.load_identity();
    const xmem::GuestAddr cell = f.at<uint32_t>(F::kCell);
    int32_t angles[3] = {0, 0, 0};
    game::Vector3 out = {9, 9, 9};
    ob::rotate_unit_vector(angles, &out);
    CHECK(out.x == 0.0f);
    CHECK(out.y == 0.0f);
    CHECK(out.z == 1.0f);
    CHECK(f.at<uint32_t>(F::kCell) == cell);
    // x angle 0x1000 (sin 0.6, cos 0.8): rotate_x takes the negated angle, whose table entry is (-0.6, 0.8); the third
    // row is then (0, 0.6, 0.8), the vector (0, 0, 1) times the matrix.
    f.set_angle(0x1000, 0.6f, 0.8f);
    f.set_angle(-0x1000, -0.6f, 0.8f);
    angles[0] = 0x1000;
    ob::rotate_unit_vector(angles, &out);
    CHECK(out.x == doctest::Approx(0.0f).epsilon(1e-6));
    CHECK(out.y == doctest::Approx(0.6f));
    CHECK(out.z == doctest::Approx(0.8f));
}

TEST_CASE("turn toward: each angle moves toward the target by at most the limit, the third is cleared") {
    F f;
    f.load_identity();
    const xmem::GuestAddr cell = f.at<uint32_t>(F::kCell);
    const game::Vector3 ahead = {0.0f, 0.0f, 1.0f};   // yaw 0, pitch 0
    int32_t angles[3] = {100, -50, 7};
    ob::turn_toward(angles, &ahead, 30);
    CHECK(angles[0] == 70);    // 0 - 100 = -100 is below -30: 100 - 30
    CHECK(angles[1] == -20);   // 0 - (-50) = 50 is above 30: -50 + 30
    CHECK(angles[2] == 0);
    CHECK(f.at<uint32_t>(F::kCell) == cell);
    ob::turn_toward(angles, &ahead, 30);
    CHECK(angles[0] == 40);
    CHECK(angles[1] == 0);     // within 30 of the target: lands on it
    int32_t near[3] = {5, -5, 9};
    ob::turn_toward(near, &ahead, 30);
    CHECK(near[0] == 0);
    CHECK(near[1] == 0);
    // The difference is a signed 16-bit angle: from 65541 (0x10005) to 0 it is -5, not -65541, and from -65531 to 0 it is
    // 0xFFFB = -5 as well, so both land on the target.
    int32_t wrapped[3] = {65541, -65531, 0};
    ob::turn_toward(wrapped, &ahead, 30);
    CHECK(wrapped[0] == 0);
    CHECK(wrapped[1] == 0);
}

TEST_CASE("turn toward: a direction with x and z both under 0.001 changes nothing, not even the matrix stack") {
    F f;
    f.load_identity();
    const game::Vector3 tiny = {0.0005f, 1.0f, -0.0009f};
    int32_t angles[3] = {100, -50, 7};
    ob::turn_toward(angles, &tiny, 30);
    CHECK(angles[0] == 100);
    CHECK(angles[1] == -50);
    CHECK(angles[2] == 7);
    // One above the dead zone is enough to turn (|x| = 0.001 is not below it).
    const game::Vector3 edge = {0.001f, 1.0f, 0.0f};
    int32_t other[3] = {1000, 1000, 7};
    ob::turn_toward(other, &edge, 30);
    CHECK(other[2] == 0);
}
