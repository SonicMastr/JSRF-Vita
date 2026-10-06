// Placing a spot by the current matrix (game/src/graffiti/placement.cpp): 0x0003EA80 and 0x0003F3D0.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "graffiti/graffiti.h"
#include "graffiti_world_fixture.h"
#include "math_fixture.h"

namespace g = game::graffiti;
using game::Vector3;
using test_support::bits_of;
using test_support::GraffitiWorldFixture;

namespace {

// A definition and a spot laid out by hand: the definition at kDefinition with its slots and parts after it, the spot at
// kSpot with its slots and parts after it.
constexpr xmem::GuestAddr kDefinition = GraffitiWorldFixture::kData;
constexpr xmem::GuestAddr kSlotDefinitions = kDefinition + 0x100;   // two, 0xA8 apart
constexpr xmem::GuestAddr kDefinitionPoints = kDefinition + 0x300;
constexpr xmem::GuestAddr kDefinitionPlanes = kDefinition + 0x400;
constexpr xmem::GuestAddr kDefinitionMatrix = kDefinition + 0x500;
constexpr xmem::GuestAddr kSpot = GraffitiWorldFixture::kData + 0x1000;
constexpr xmem::GuestAddr kSpotSlots = kSpot + 0x200;               // two, 0xB8 apart
constexpr xmem::GuestAddr kSpotPoints = kSpot + 0x400;
constexpr xmem::GuestAddr kSpotPlanes = kSpot + 0x500;
constexpr xmem::GuestAddr kSpotMatrix = kSpot + 0x600;
constexpr uint32_t kKey = 0x340;

// A point numbered n: (n, n + 0.5, n + 0.25), so every one differs.
Vector3 numbered(float n) {
    return {n, n + 0.5f, n + 0.25f};
}
// What the test's current matrix (scale 2, then (10, 20, 30)) does to a point, and to a direction.
Vector3 moved(Vector3 p) {
    return {2 * p.x + 10, 2 * p.y + 20, 2 * p.z + 30};
}
Vector3 turned(Vector3 v) {
    return {2 * v.x, 2 * v.y, 2 * v.z};
}
bool same(Vector3 a, Vector3 b) {
    return bits_of(a.x) == bits_of(b.x) && bits_of(a.y) == bits_of(b.y) && bits_of(a.z) == bits_of(b.z);
}

void fill_volume(game::draw::Volume& volume, float base) {
    for (int i = 0; i < 6; ++i) {
        volume.points[i] = numbered(base + float(i));
        volume.normals[i] = numbered(base + 10.0f + float(i));
    }
}

void check_volume(const game::draw::Volume& out, float base) {
    for (int i = 0; i < 6; ++i) {
        CHECK(same(out.points[i], moved(numbered(base + float(i)))));
        CHECK(same(out.normals[i], turned(numbered(base + 10.0f + float(i)))));
    }
}

struct Placement {
    GraffitiWorldFixture f;
    g::SpotDefinition& definition;
    g::Spot& spot;

    explicit Placement(bool parts)
        : definition(f.at<g::SpotDefinition>(kDefinition)), spot(f.at<g::Spot>(kSpot)) {
        game::matrix::Matrix& m = f.current();
        std::memset(&m, 0, sizeof m);
        m.m[0][0] = m.m[1][1] = m.m[2][2] = 2.0f;
        m.m[3][0] = 10.0f;
        m.m[3][1] = 20.0f;
        m.m[3][2] = 30.0f;
        m.m[3][3] = 1.0f;

        fill_volume(definition.bounds, 100.0f);
        definition.slots = kSlotDefinitions;
        definition.slot_count = 7;   // the spot's own count is the one used
        for (uint32_t i = 0; i < 2; ++i) {
            g::SlotDefinition& slot = f.at<g::SlotDefinition>(kSlotDefinitions + i * 0xA8);
            fill_volume(slot.bounds, 200.0f + 50.0f * float(i));
            slot.point_a = numbered(300.0f + float(i));
            slot.point_b = numbered(310.0f + float(i));
        }
        spot.definition = kDefinition;
        spot.slots = kSpotSlots;
        spot.slot_count = 2;
        if (parts) {
            g::SpotPoints& points = f.at<g::SpotPoints>(kDefinitionPoints);
            for (int i = 0; i < 5; ++i) points.points[i] = numbered(400.0f + float(i));
            points.direction = numbered(410.0f);
            fill_volume(f.at<game::draw::Volume>(kDefinitionPlanes), 500.0f);
            game::matrix::Matrix& own = f.at<game::matrix::Matrix>(kDefinitionMatrix);
            std::memset(&own, 0, sizeof own);
            own.m[0][0] = own.m[1][1] = own.m[2][2] = own.m[3][3] = 1.0f;
            own.m[3][0] = 1.0f;
            own.m[3][1] = 2.0f;
            own.m[3][2] = 3.0f;
            definition.points = kDefinitionPoints;
            definition.planes = kDefinitionPlanes;
            definition.matrix = kDefinitionMatrix;
            spot.points = kSpotPoints;
            spot.planes = kSpotPlanes;
            spot.matrix = kSpotMatrix;
        }
        // Bytes the placing leaves alone.
        for (uint32_t i = 0; i < 2; ++i) f.at<uint32_t>(kSpotSlots + i * 0xB8 + 0x90) = 0xDDDDDDDD;
        f.at<uint32_t>(kSpotPoints + 0x48) = 0xDDDDDDDD;
    }

    void check_placed(bool parts) {
        check_volume(spot.bounds, 100.0f);
        for (uint32_t i = 0; i < 2; ++i) {
            const g::SpotSlot& slot = f.at<g::SpotSlot>(kSpotSlots + i * 0xB8);
            check_volume(slot.bounds, 200.0f + 50.0f * float(i));
            CHECK(same(slot.point_a, moved(numbered(300.0f + float(i)))));
            CHECK(same(slot.point_b, moved(numbered(310.0f + float(i)))));
            CHECK(slot.value_0x90 == 0xDDDDDDDDu);
        }
        CHECK(f.at<uint32_t>(kSpotSlots + 2 * 0xB8) == 0u);   // a third slot is not written
        if (!parts) return;
        const g::SpotPoints& points = f.at<g::SpotPoints>(kSpotPoints);
        for (int i = 0; i < 5; ++i) CHECK(same(points.points[i], moved(numbered(400.0f + float(i)))));
        CHECK(same(points.direction, turned(numbered(410.0f))));
        CHECK(f.at<uint32_t>(kSpotPoints + 0x48) == 0xDDDDDDDDu);
        check_volume(f.at<game::draw::Volume>(kSpotPlanes), 500.0f);
        // The definition's matrix times the current one (0x001BADB0): rows 0-2 scale by 2, row 3 is (1,2,3) moved.
        const game::matrix::Matrix& own = f.at<game::matrix::Matrix>(kSpotMatrix);
        CHECK(own.m[0][0] == 2.0f);
        CHECK(own.m[1][1] == 2.0f);
        CHECK(own.m[2][2] == 2.0f);
        CHECK(own.m[0][1] == 0.0f);
        CHECK(own.m[3][0] == 12.0f);
        CHECK(own.m[3][1] == 24.0f);
        CHECK(own.m[3][2] == 36.0f);
        CHECK(own.m[3][3] == 1.0f);
        // The stack is back where it was, with the current matrix unchanged.
        CHECK(f.at<uint32_t>(game::matrix::kCurrentCell) == GraffitiWorldFixture::kFirstMatrix);
        CHECK(f.current().m[3][0] == 10.0f);
        CHECK(f.current().m[0][0] == 2.0f);
    }
};

}  // namespace

TEST_CASE("graffiti: placing a spot moves its bounds, its slots and its parts by the current matrix") {
    Placement p(true);
    g::place_spot(&p.f.registry(), &p.spot);
    p.check_placed(true);
}

TEST_CASE("graffiti: placing a spot with no parts and no slots moves only its bounds") {
    Placement p(false);
    p.spot.slot_count = 0;
    g::place_spot(&p.f.registry(), &p.spot);
    check_volume(p.spot.bounds, 100.0f);
    CHECK(p.f.at<uint32_t>(kSpotSlots) == 0u);
    CHECK(p.f.at<uint32_t>(kSpotMatrix) == 0u);
    CHECK(p.f.at<uint32_t>(game::matrix::kCurrentCell) == GraffitiWorldFixture::kFirstMatrix);
    CHECK(p.f.at<uint32_t>(GraffitiWorldFixture::kFirstMatrix + 0x40) == 0u);   // nothing was pushed
}

TEST_CASE("graffiti: placing a spot by its key places the spot the key finds, and nothing for a missing key") {
    Placement p(false);
    p.f.add_spot(kSpot, kKey);
    g::place_spot_by_key(&p.f.registry(), kKey + 0x100);   // same bucket, other key
    CHECK(p.spot.bounds.points[0].x == 0.0f);
    g::place_spot_by_key(&p.f.registry(), kKey);
    p.check_placed(false);
}
