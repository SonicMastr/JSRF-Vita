// The scene object (game/src/stage/scene.cpp): the slot update over sets of records and items, the two overlay draws
// (every call a virtual one, recorded by the fixture) and the deleting destructor.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "crt/malloc.h"
#include "matrix_fixture.h"
#include "stage/scene.h"
#include "stage_fixture.h"

namespace st = game::stage;
using game::Vector3;
using test_support::RecordedCall;
using test_support::StageFixture;
using test_support::StageHeapFixture;

namespace {

constexpr xmem::GuestAddr kScene = StageFixture::kObjects;
constexpr xmem::GuestAddr kSets = kScene + 0x1000;      // SceneSets, 0x20 apart
constexpr xmem::GuestAddr kRecords = kScene + 0x4000;   // SceneRecords of the sets, 0x1D8 each
constexpr xmem::GuestAddr kItems = kScene + 0x2000;     // SceneItems, 0x50 apart
constexpr xmem::GuestAddr kCorners = kScene + 0x8000;   // triangle corners

constexpr uint32_t kUnset = 0x55555555u;   // what a test fills the slots with, to see which one a function writes

struct SceneFixture : StageFixture {
    st::SceneObject* scene() { return xmem::host<st::SceneObject>(kScene); }
    st::SceneSet* set(uint32_t n) { return xmem::host<st::SceneSet>(kSets + n * 0x20); }
    st::SceneRecord* record(uint32_t n) { return xmem::host<st::SceneRecord>(kRecords + n * sizeof(st::SceneRecord)); }
    st::SceneItem* item(uint32_t n) { return xmem::host<st::SceneItem>(kItems + n * 0x50); }

    SceneFixture() { at<uint32_t>(0x0022E57C) = 0x7FFFFFFFu; }

    // Set n holds `count` records starting at record `first`; sets and items are chained in order.
    void link_set(uint32_t n, uint32_t id, uint32_t first, uint32_t count, bool last) {
        set(n)->id = id;
        set(n)->records = kRecords + first * sizeof(st::SceneRecord);
        set(n)->count = count;
        set(n)->next = last ? 0 : kSets + (n + 1) * 0x20;
        if (n == 0) scene()->sets = kSets;
    }
    void link_item(uint32_t n, uint32_t id, uint32_t value, bool last) {
        item(n)->id = id;
        item(n)->value = value;
        item(n)->next = last ? 0 : kItems + (n + 1) * 0x50;
        if (n == 0) scene()->items = kItems;
    }
    // A triangle on the plane y = 0 (z >= x half of the unit square), in the record's triangle `t`, with corners at
    // `corners` (guest memory: the triangle keeps their addresses).
    void place_triangle(game::math::Triangle& t, xmem::GuestAddr corners, float dx, float dz) {
        const Vector3 v[3] = {{dx, 0, dz}, {dx, 0, dz + 1}, {dx + 1, 0, dz + 1}};
        write(corners, v, sizeof v);
        game::math::make_triangle_with_vertices(&t, xmem::host<Vector3>(corners), xmem::host<Vector3>(corners + 12),
                                                xmem::host<Vector3>(corners + 24));
    }
    // Moves every triangle of record n far away, so that none is crossed, and fills the slots with kUnset.
    void clear_record(uint32_t n) {
        st::SceneRecord* r = record(n);
        r->kind = 0;
        for (int t = 0; t < 4; ++t) {
            game::math::Triangle* tri[4] = {&r->triangle_a, &r->triangle_b, &r->triangle_c, &r->triangle_d};
            place_triangle(*tri[t], kCorners + (n * 4 + t) * 0x40, 100.0f + 10 * t, 100.0f);
        }
        for (uint32_t& slot : r->slots) slot = kUnset;
    }
    void segment_for(uint32_t item_n, Vector3 a, Vector3 b) { game::math::make_segment(&item(item_n)->segment, &a, &b); }
};

}  // namespace

TEST_CASE("stage scene: the slot table starts at -1 and each item's value goes to its id") {
    SceneFixture f;
    f.scene()->sets = 0;
    f.link_item(0, 3, 0x30, false);
    f.link_item(1, 31, 0x310, true);
    for (uint32_t& slot : f.scene()->slot_table) slot = 0x12345678;
    st::update_scene_slots(f.scene());
    for (uint32_t i = 0; i < 32; ++i) {
        const uint32_t want = i == 3 ? 0x30 : i == 31 ? 0x310 : 0xFFFFFFFFu;
        CHECK(f.scene()->slot_table[i] == want);
    }
}

TEST_CASE("stage scene: a kind 0 record's first triangle gives the value to an item moving against its normal") {
    SceneFixture f;
    f.link_set(0, 99, 0, 1, true);
    f.clear_record(0);
    f.place_triangle(f.record(0)->triangle_a, kCorners + 0x800, 0, 0);   // the only triangle in reach
    f.link_item(0, 5, 0xAB, true);
    f.segment_for(0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});   // downwards: against the +y normal
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[5] == 0xAB);
    CHECK(f.record(0)->slots[4] == kUnset);
    // Upwards (the same plane crossed from below): the normal and the direction agree, so -1.
    f.record(0)->slots[5] = kUnset;
    f.segment_for(0, {0.25f, -1, 0.75f}, {0.25f, 1, 0.75f});
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[5] == 0xFFFFFFFFu);
}

TEST_CASE("stage scene: the second triangle uses the first's normal, the third and fourth the third's, the other way round") {
    SceneFixture f;
    f.link_set(0, 99, 0, 1, true);
    f.link_item(0, 2, 0xCD, true);
    // Second triangle crossed downwards: the value.
    f.clear_record(0);
    f.place_triangle(f.record(0)->triangle_b, kCorners + 0x800, 0, 0);
    f.segment_for(0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[2] == 0xCD);
    // Third triangle crossed downwards: -1; crossed upwards: the value.
    f.clear_record(0);
    f.place_triangle(f.record(0)->triangle_c, kCorners + 0x800, 0, 0);
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[2] == 0xFFFFFFFFu);
    f.clear_record(0);
    f.place_triangle(f.record(0)->triangle_c, kCorners + 0x800, 0, 0);
    f.segment_for(0, {0.25f, -1, 0.75f}, {0.25f, 1, 0.75f});
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[2] == 0xCD);
    // Fourth triangle, downwards: -1, using the third's normal (which is far away and faces +y as well).
    f.clear_record(0);
    f.place_triangle(f.record(0)->triangle_d, kCorners + 0x800, 0, 0);
    f.segment_for(0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[2] == 0xFFFFFFFFu);
}

TEST_CASE("stage scene: later triangles overwrite earlier ones; nothing crossed leaves the slot alone") {
    SceneFixture f;
    f.link_set(0, 99, 0, 1, true);
    f.link_item(0, 2, 0xCD, true);
    f.clear_record(0);
    f.place_triangle(f.record(0)->triangle_a, kCorners + 0x800, 0, 0);
    f.place_triangle(f.record(0)->triangle_c, kCorners + 0x900, 0, 0);
    f.segment_for(0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[2] == 0xFFFFFFFFu);   // a gave the value, c's -1 came after
    f.clear_record(0);
    f.segment_for(0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[2] == kUnset);
}

TEST_CASE("stage scene: kinds 1 and 2 test the item's point against the record's volume; other kinds are skipped") {
    SceneFixture f;
    f.link_set(0, 99, 0, 3, true);
    for (uint32_t n = 0; n < 3; ++n) {
        f.record(n)->kind = n + 1;   // 1, 2, 3
        test_support::write_box(f.record(n)->volume, {0, 0, 0}, {10, 10, 10});
        for (uint32_t& slot : f.record(n)->slots) slot = kUnset;
    }
    f.link_item(0, 4, 0x77, false);
    f.link_item(1, 6, 0x88, true);
    f.item(0)->point = {5, 5, 5};      // inside
    f.item(1)->point = {50, 5, 5};     // outside
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[4] == 0x77);
    CHECK(f.record(0)->slots[6] == 0xFFFFFFFFu);
    CHECK(f.record(1)->slots[4] == 0x77);
    CHECK(f.record(1)->slots[6] == 0xFFFFFFFFu);
    CHECK(f.record(2)->slots[4] == kUnset);   // kind 3
    CHECK(f.record(2)->slots[6] == kUnset);
}

TEST_CASE("stage scene: a set with the item's own id is skipped") {
    SceneFixture f;
    f.link_set(0, 4, 0, 1, false);
    f.link_set(1, 9, 1, 1, true);
    for (uint32_t n = 0; n < 2; ++n) {
        f.record(n)->kind = 1;
        test_support::write_box(f.record(n)->volume, {0, 0, 0}, {10, 10, 10});
        for (uint32_t& slot : f.record(n)->slots) slot = kUnset;
    }
    f.link_item(0, 4, 0x77, true);
    f.item(0)->point = {5, 5, 5};
    st::update_scene_slots(f.scene());
    CHECK(f.record(0)->slots[4] == kUnset);   // set 0 has id 4
    CHECK(f.record(1)->slots[4] == 0x77);
}

namespace {

constexpr xmem::GuestAddr kOverlay = kScene + 0xC00;            // the overlay object: two dwords, the objects to draw
constexpr xmem::GuestAddr kFirstObject = kScene + 0xD00;        // its first object (a model object)
constexpr xmem::GuestAddr kSecondObject = kScene + 0xE00;

void setup_overlay(SceneFixture& f) {
    f.scene()->overlay = kOverlay;
    f.scene()->overlay_arg_b8 = 0xB8;
    f.scene()->overlay_arg_bc = 0xBC;
    f.at<uint32_t>(kOverlay) = kFirstObject;
    f.at<uint32_t>(kOverlay + 4) = kSecondObject;
    f.at<uint32_t>(kFirstObject) = StageFixture::kModelVtable;
    f.at<uint32_t>(kSecondObject) = StageFixture::kModelVtable;
    const Vector3 offset_a = {1, 2, 3}, offset_b = {10, 20, 30};
    f.write(st::kOverlayOffsetA, &offset_a, sizeof offset_a);
    f.write(st::kOverlayOffsetB, &offset_b, sizeof offset_b);
}

RecordedCall wrapper_call(uint32_t slot, std::vector<uint32_t> args) {
    RecordedCall r;
    r.target = StageFixture::kWrapperTarget + slot;
    r.convention = game::guest::Convention::Stdcall;
    r.args = args;
    return r;
}
RecordedCall model_call(uint32_t model, std::vector<uint32_t> args) {
    RecordedCall r;
    r.target = StageFixture::kModelTarget + 0x14;
    r.convention = game::guest::Convention::Thiscall;
    r.ecx = model;
    r.args = args;
    return r;
}

void expect_calls(const std::vector<RecordedCall>& got, const std::vector<RecordedCall>& want) {
    REQUIRE(got.size() == want.size());
    for (size_t i = 0; i < want.size(); ++i) {
        INFO("call " << i);
        CHECK(got[i].target == want[i].target);
        CHECK(got[i].convention == want[i].convention);
        CHECK(got[i].ecx == want[i].ecx);
        CHECK(got[i].args == want[i].args);
    }
}

}  // namespace

TEST_CASE("stage overlay a: drawn when state is 1 and flags bit 1 is clear: device, identity matrix, offset, two objects") {
    SceneFixture f;
    setup_overlay(f);
    f.scene()->state = 1;
    f.scene()->flags = 0x0D;   // bit 1 clear
    f.current_matrix() = test_support::numbered_matrix();
    game::matrix::Matrix at_first_object, at_second_object;
    f.on_call = [&](const RecordedCall& c) {
        if (c.ecx == kFirstObject) at_first_object = f.current_matrix();
        if (c.ecx == kSecondObject) at_second_object = f.current_matrix();
        return 0u;
    };
    st::draw_overlay_a(f.scene(), 0);
    constexpr uint32_t kWrapper = StageFixture::kWrapper;
    expect_calls(f.calls, {
        wrapper_call(0x84, {kWrapper, 0xC1B40000u}),
        wrapper_call(0x7C, {kWrapper, 0x222, 0x447A0000u, 0x44A28000u}),
        model_call(kFirstObject, {0xB8, 0xBC}),
        model_call(kSecondObject, {0, 0}),
        wrapper_call(0x84, {kWrapper, 0}),
    });
    // The matrix was reset to identity, then moved by the vector at 0x001FB8B4: (1, 2, 3) in row 3.
    CHECK(at_first_object.m[0][0] == 1.0f);
    CHECK(at_first_object.m[1][1] == 1.0f);
    CHECK(at_first_object.m[3][0] == 1.0f);
    CHECK(at_first_object.m[3][1] == 2.0f);
    CHECK(at_first_object.m[3][2] == 3.0f);
    CHECK(test_support::same_bits(at_first_object, at_second_object));
}

TEST_CASE("stage overlay a: not drawn unless state is 1, or when bit 1 of the flags is set") {
    SceneFixture f;
    setup_overlay(f);
    f.scene()->state = 0;
    f.scene()->flags = 0;
    st::draw_overlay_a(f.scene(), 0);
    f.scene()->state = 2;
    st::draw_overlay_a(f.scene(), 0);
    f.scene()->state = 1;
    f.scene()->flags = 2;
    st::draw_overlay_a(f.scene(), 0);
    CHECK(f.calls.empty());
}

TEST_CASE("stage overlay b: drawn when bit 3 is set and bit 1 clear, moved by the second vector") {
    SceneFixture f;
    setup_overlay(f);
    f.scene()->state = 0;   // not required here
    f.scene()->flags = 8;
    game::matrix::Matrix seen;
    f.on_call = [&](const RecordedCall& c) {
        if (c.ecx == kFirstObject) seen = f.current_matrix();
        return 0u;
    };
    st::draw_overlay_b(f.scene(), 0);
    CHECK(f.calls.size() == 5);
    CHECK(seen.m[3][0] == 10.0f);
    CHECK(seen.m[3][1] == 20.0f);
    CHECK(seen.m[3][2] == 30.0f);
    f.calls.clear();
    f.scene()->flags = 0x0A;   // bit 1 set: no draw
    st::draw_overlay_b(f.scene(), 0);
    f.scene()->flags = 0x05;   // bit 3 clear: no draw
    st::draw_overlay_b(f.scene(), 0);
    CHECK(f.calls.empty());
}

TEST_CASE("stage scene: the destructor stores the vtable and frees the scene only when bit 0 is set") {
    StageHeapFixture f;
    const xmem::GuestAddr s = game::crt::malloc(0x100);
    st::SceneObject* scene = xmem::host<st::SceneObject>(s);
    CHECK(st::destroy_scene_object(scene, 2) == scene);
    CHECK(scene->vtable == st::kSceneObjectVtable);
    CHECK(game::crt::malloc(0x100) != s);
    st::destroy_scene_object(scene, 1);
    CHECK(game::crt::malloc(0x100) == s);
}
