// The zone list at 0x001EFC74 (game/src/media/zones.cpp) and the point-in-volume test 0x0004A6F0 (volume.cpp), and the
// folded functions 0x00043700 and 0x00039A40 (game/src/common/event_folded.cpp).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "common/event_folded.h"
#include "crt/malloc.h"
#include "media/media.h"
#include "media_fixture.h"

namespace ld = game::media;
using game::Vector3;
using test_support::MediaFixture;

namespace {

// An axis-aligned box from lo to hi, its six planes with outward normals: a point is inside when, for every plane,
// (plane point - point) . normal >= 0.
ld::Volume box(Vector3 lo, Vector3 hi) {
    ld::Volume v{};
    v.plane_points[0] = {lo.x, 0, 0};
    v.plane_normals[0] = {-1, 0, 0};
    v.plane_points[1] = {hi.x, 0, 0};
    v.plane_normals[1] = {1, 0, 0};
    v.plane_points[2] = {0, lo.y, 0};
    v.plane_normals[2] = {0, -1, 0};
    v.plane_points[3] = {0, hi.y, 0};
    v.plane_normals[3] = {0, 1, 0};
    v.plane_points[4] = {0, 0, lo.z};
    v.plane_normals[4] = {0, 0, -1};
    v.plane_points[5] = {0, 0, hi.z};
    v.plane_normals[5] = {0, 0, 1};
    return v;
}

void empty_zone_list(MediaFixture& f) {
    ld::ZoneList& z = f.zone_list();
    z.vtable = ld::kZoneListVtable;
    z.zones = 0;
    z.zones_tail = ld::kZoneList + 4;   // the XBE's initial data: each tail is the address of its head
    z.probes = 0;
    z.probes_tail = ld::kZoneList + 0xC;
}

// Writes a zone source whose every dword is distinct: dword i is base + i.
void write_source(MediaFixture& f, xmem::GuestAddr at, uint32_t base, const ld::Volume& volume) {
    for (uint32_t i = 0; i < sizeof(ld::ZoneSource) / 4; ++i) f.at<uint32_t>(at + 4 * i) = base + i;
    f.at<ld::Volume>(at) = volume;
}

}  // namespace

TEST_CASE("media: point_in_volume is 1 inside or on a plane, 0 outside any plane, and 1 for NaN") {
    MediaFixture f;
    const ld::Volume v = box({0, 0, 0}, {2, 3, 4});
    const Vector3 inside = {1, 1, 1}, on_plane = {2, 3, 0}, past_y = {1, 3.5f, 1}, past_lo_z = {1, 1, -0.25f};
    CHECK(ld::point_in_volume(&inside, &v) == 1u);
    CHECK(ld::point_in_volume(&on_plane, &v) == 1u);   // a dot product of 0 is not < 0
    CHECK(ld::point_in_volume(&past_y, &v) == 0u);
    CHECK(ld::point_in_volume(&past_lo_z, &v) == 0u);
    const Vector3 nan = {std::nanf(""), 100, 100};
    CHECK(ld::point_in_volume(&nan, &v) == 1u);        // unordered: FCOMP sets C0, C2 and C3, so no exit
}

TEST_CASE("media: point_in_volume compares the x87 dot product unrounded, summed (x + y) + z") {
    MediaFixture f;
    // Every plane but the first is the origin's own with a zero normal, so only plane 0 decides. Plane 0's point minus
    // the origin is (-1, 2^60, -2^60) and its normal (1, 1, 1): (-1 + 2^60) rounds to 2^60 in a double, so the sum is
    // 0 and the point is inside; summed x + (y + z), it would be -1 and outside.
    ld::Volume v{};
    v.plane_points[0] = {-1.0f, std::ldexp(1.0f, 60), -std::ldexp(1.0f, 60)};
    v.plane_normals[0] = {1, 1, 1};
    const Vector3 origin = {0, 0, 0};
    CHECK(ld::point_in_volume(&origin, &v) == 1u);
    v.plane_points[0] = {-1.0f, 0, 0};
    CHECK(ld::point_in_volume(&origin, &v) == 0u);
}

TEST_CASE("media: add_zone copies a source into a new zone and appends it; remove_zone unlinks and frees it") {
    MediaFixture f;
    empty_zone_list(f);
    ld::ZoneList& z = f.zone_list();
    const xmem::GuestAddr s1 = MediaFixture::kFiles, s2 = s1 + 0x100, s3 = s1 + 0x200;
    write_source(f, s1, 0x1000, box({0, 0, 0}, {1, 1, 1}));
    write_source(f, s2, 0x2000, box({0, 0, 0}, {2, 2, 2}));
    write_source(f, s3, 0x3000, box({0, 0, 0}, {3, 3, 3}));
    const ld::ZoneSource& a = f.at<ld::ZoneSource>(s1);

    const xmem::GuestAddr first = ld::add_zone(&z, &a);
    REQUIRE(first != 0u);
    const ld::Zone& zone = f.at<ld::Zone>(first);
    CHECK(std::memcmp(&zone.volume, &a.volume, sizeof(ld::Volume)) == 0);
    CHECK(zone.settings.a == 0x1000u + 0x90 / 4);   // source +0x90
    CHECK(zone.settings.d == 0x1000u + 0x94 / 4);   // source +0x94
    for (uint32_t i = 0; i < 3; ++i) CHECK(zone.settings.b[i] == 0x1000u + 0xA0 / 4 + i);   // source +0xA0
    for (uint32_t i = 0; i < 8; ++i) CHECK(zone.settings.c[i] == 0x1000u + 0xAC / 4 + i);   // source +0xAC
    CHECK(zone.next == 0u);
    CHECK(zone.link == ld::kZoneList + 4);
    CHECK(z.zones == first);
    CHECK(z.zones_tail == first + 0xC8);

    const xmem::GuestAddr second = ld::add_zone(&z, &f.at<ld::ZoneSource>(s2));
    const xmem::GuestAddr third = ld::add_zone(&z, &f.at<ld::ZoneSource>(s3));
    CHECK(f.at<ld::Zone>(first).next == second);
    CHECK(f.at<ld::Zone>(second).link == first + 0xC8);
    CHECK(f.at<ld::Zone>(second).next == third);
    CHECK(f.at<ld::Zone>(third).link == second + 0xC8);
    CHECK(z.zones_tail == third + 0xC8);

    ld::remove_zone(&z, second);   // the middle: its successor takes its link
    CHECK(f.at<ld::Zone>(first).next == third);
    CHECK(f.at<ld::Zone>(third).link == first + 0xC8);
    CHECK(z.zones_tail == third + 0xC8);
    ld::remove_zone(&z, third);   // the last: the tail goes back to its link
    CHECK(f.at<ld::Zone>(first).next == 0u);
    CHECK(z.zones_tail == first + 0xC8);
    ld::remove_zone(&z, first);   // the only one: the list is empty again
    CHECK(z.zones == 0u);
    CHECK(z.zones_tail == ld::kZoneList + 4);
    CHECK(f.heap_empty());
}

TEST_CASE("media: add_probe appends a probe with only its links set") {
    MediaFixture f;
    empty_zone_list(f);
    ld::ZoneList& z = f.zone_list();
    const xmem::GuestAddr dirty = game::crt::malloc(uint32_t(sizeof(ld::Probe)));
    for (uint32_t i = 0; i < sizeof(ld::Probe); ++i) f.at<uint8_t>(dirty + i) = 0xCD;
    game::crt::free(dirty);

    const xmem::GuestAddr first = ld::add_probe(&z);
    CHECK(first == dirty);
    CHECK(z.probes == first);
    CHECK(z.probes_tail == first + 0x48);
    CHECK(f.at<ld::Probe>(first).link == ld::kZoneList + 0xC);
    CHECK(f.at<ld::Probe>(first).next == 0u);
    CHECK(f.at<uint32_t>(first) == 0xCDCDCDCDu);   // the position is the caller's to set
    CHECK(f.at<ld::Probe>(first).inside == 0xCDCDCDCDu);

    const xmem::GuestAddr second = ld::add_probe(&z);
    CHECK(f.at<ld::Probe>(first).next == second);
    CHECK(f.at<ld::Probe>(second).link == first + 0x48);
    CHECK(z.probes_tail == second + 0x48);
}

TEST_CASE("media: update_probes gives each probe the settings of the first zone around it") {
    MediaFixture f;
    empty_zone_list(f);
    ld::ZoneList& z = f.zone_list();
    // No zones, no probes: nothing to do.
    ld::update_probes(&z);

    const xmem::GuestAddr s1 = MediaFixture::kFiles, s2 = s1 + 0x100;
    write_source(f, s1, 0x1000, box({0, 0, 0}, {4, 4, 4}));
    write_source(f, s2, 0x2000, box({2, 2, 2}, {8, 8, 8}));
    const xmem::GuestAddr zone1 = ld::add_zone(&z, &f.at<ld::ZoneSource>(s1));
    const xmem::GuestAddr zone2 = ld::add_zone(&z, &f.at<ld::ZoneSource>(s2));
    const xmem::GuestAddr in_both = ld::add_probe(&z);
    const xmem::GuestAddr in_second = ld::add_probe(&z);
    const xmem::GuestAddr in_none = ld::add_probe(&z);
    f.at<ld::Probe>(in_both).position = {3, 3, 3};
    f.at<ld::Probe>(in_second).position = {6, 6, 6};
    f.at<ld::Probe>(in_none).position = {9, 1, 1};
    for (xmem::GuestAddr p : {in_both, in_second, in_none}) {
        f.at<ld::Probe>(p).inside = 7;
        std::memset(&f.at<ld::Probe>(p).settings, 0xEE, sizeof(ld::ZoneSettings));
    }

    ld::update_probes(&z);
    const ld::ZoneSettings& settings1 = f.at<ld::Zone>(zone1).settings;
    const ld::ZoneSettings& settings2 = f.at<ld::Zone>(zone2).settings;
    CHECK(f.at<ld::Probe>(in_both).inside == 1u);
    CHECK(std::memcmp(&f.at<ld::Probe>(in_both).settings, &settings1, sizeof(ld::ZoneSettings)) == 0);
    CHECK(f.at<ld::Probe>(in_second).inside == 1u);
    CHECK(std::memcmp(&f.at<ld::Probe>(in_second).settings, &settings2, sizeof(ld::ZoneSettings)) == 0);
    CHECK(f.at<ld::Probe>(in_none).inside == 0u);
    CHECK(f.at<ld::Probe>(in_none).settings.a == 0xEEEEEEEEu);   // untouched
    CHECK(f.at<ld::Probe>(in_none).settings.d == 0xEEEEEEEEu);
    // The links are untouched.
    CHECK(f.at<ld::Probe>(in_both).next == in_second);
    CHECK(f.at<ld::Probe>(in_none).next == 0u);

    // With the zones gone, every probe is outside.
    ld::remove_zone(&z, zone1);
    ld::remove_zone(&z, zone2);
    ld::update_probes(&z);
    CHECK(f.at<ld::Probe>(in_both).inside == 0u);
    CHECK(f.at<ld::Probe>(in_both).settings.a == settings1.a);   // the last settings stay
}

TEST_CASE("media: destroy_zone_list puts the vtable back, frees the object only for flag bit 0, and returns it") {
    MediaFixture f;
    ld::ZoneList& z = f.zone_list();
    z.vtable = 0x12345678;
    CHECK(ld::destroy_zone_list(&z, 0) == ld::kZoneList);
    CHECK(z.vtable == ld::kZoneListVtable);
    z.vtable = 0;
    CHECK(ld::destroy_zone_list(&z, 0xFFFFFF00) == ld::kZoneList);   // only bit 0 of the low byte counts
    CHECK(z.vtable == ld::kZoneListVtable);

    // A zone list on the heap, deleted.
    const xmem::GuestAddr heap_list = game::crt::malloc(uint32_t(sizeof(ld::ZoneList)));
    CHECK(ld::destroy_zone_list(&f.at<ld::ZoneList>(heap_list), 0x101) == heap_list);
    CHECK(f.heap_empty());
}

// --- Folded functions (game/src/common/event_folded.cpp) ---

TEST_CASE("common: read_dword_at_0 is the object's first dword") {
    MediaFixture f;
    f.at<uint32_t>(ld::kLanguage) = 0x80000005;
    CHECK(game::common::read_dword_at_0(&f.at<uint32_t>(ld::kLanguage)) == 0x80000005u);
}

TEST_CASE("common: remove_node_of_list_at_0c unlinks a probe as the zone list's own code links it, and frees it") {
    MediaFixture f;
    empty_zone_list(f);
    ld::ZoneList& z = f.zone_list();
    game::common::ListAt0C& list = f.at<game::common::ListAt0C>(ld::kZoneList);
    const xmem::GuestAddr first = ld::add_probe(&z);
    const xmem::GuestAddr second = ld::add_probe(&z);
    const xmem::GuestAddr third = ld::add_probe(&z);

    game::common::remove_node_of_list_at_0c(&list, second);
    CHECK(f.at<ld::Probe>(first).next == third);
    CHECK(f.at<ld::Probe>(third).link == first + 0x48);
    CHECK(z.probes_tail == third + 0x48);
    game::common::remove_node_of_list_at_0c(&list, third);
    CHECK(f.at<ld::Probe>(first).next == 0u);
    CHECK(z.probes_tail == first + 0x48);
    game::common::remove_node_of_list_at_0c(&list, first);
    CHECK(z.probes == 0u);
    CHECK(z.probes_tail == ld::kZoneList + 0xC);
    CHECK(f.heap_empty());
}
