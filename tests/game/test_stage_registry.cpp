// The position registry (game/src/stage/registry.cpp): construction, the entries' lookups and links over the CRT's heap,
// and the listeners' choice of an entry (distance, height, direction, mask, groups, the line and its tie rule).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "crt/malloc.h"
#include "stage/registry.h"
#include "stage_fixture.h"

namespace st = game::stage;
using game::Vector3;
using test_support::StageHeapFixture;

namespace {

constexpr xmem::GuestAddr kRegistry = StageHeapFixture::kObjects;
constexpr xmem::GuestAddr kListeners = StageHeapFixture::kObjects + 0x2000;   // 0x6C bytes each
constexpr xmem::GuestAddr kAngleTable = StageHeapFixture::kObjects + 0x8000;

struct RegistryFixture : StageHeapFixture {
    st::PositionRegistry* registry() { return xmem::host<st::PositionRegistry>(kRegistry); }
    st::RegistryEntry* entry(uint32_t id) { return xmem::host<st::RegistryEntry>(st::find_entry(registry(), id)); }
    st::RegistryListener* listener(uint32_t n) { return xmem::host<st::RegistryListener>(kListeners + n * 0x6C); }

    RegistryFixture() {
        st::construct_position_registry(registry());
        // A binary angle's cosine from the table at 0x00264BA4: entry (angle >> 4) & 0xFFF is (sin, cos). The half angle
        // 0x1000 (index 0x100) has the cosine 0.5: entries within 60 degrees of the listener's facing are taken.
        at<uint32_t>(0x00264BA4) = kAngleTable;
        at<float>(kAngleTable + 0x100 * 8 + 4) = 0.5f;
    }
    // A listener facing +x at the origin, looking along the x axis, that takes entries with bit 0 within 1..100 and 5 up
    // and down, and chooses by distance to its line.
    void make_listener(uint32_t n, uint32_t value) {
        st::RegistryListener* l = listener(n);
        std::memset(l, 0, sizeof *l);
        l->direction = {1, 0, 0};
        l->line_direction = {1, 0, 0};
        l->angle = 0x2000;
        l->minimum_distance = 1.0f;
        for (float& m : l->maximum_distance) m = 100.0f;
        l->height_above = 5.0f;
        l->height_below = 5.0f;
        l->value = value;
        l->owner = 77;
        l->mask = 1;
        l->chosen = 0xFFFFFFFFu;
        if (n == 0) registry()->first_listener = kListeners;
        else xmem::host<st::RegistryListener>(kListeners + (n - 1) * 0x6C)->next = kListeners + n * 0x6C;
    }
    uint32_t add(Vector3 position, uint32_t bit = 0, uint32_t flag = 0, uint32_t owner = 5, uint32_t group = 0xFFFFFFFFu) {
        const uint32_t id = st::add_entry(registry(), bit, flag, owner, group);
        const uint32_t words[3] = {*reinterpret_cast<uint32_t*>(&position.x), *reinterpret_cast<uint32_t*>(&position.y),
                                   *reinterpret_cast<uint32_t*>(&position.z)};
        st::set_entry_position(registry(), id, words);
        return id;
    }
};

}  // namespace

TEST_CASE("stage registry: the constructor empties the lists and buckets and starts the ids at 1") {
    StageHeapFixture f;
    st::PositionRegistry* r = xmem::host<st::PositionRegistry>(kRegistry);
    for (uint32_t i = 0; i < 0x820; i += 4) f.at<uint32_t>(kRegistry + i) = 0xCCCCCCCCu;
    CHECK(st::construct_position_registry(r) == r);
    CHECK(r->vtable == st::kPositionRegistryVtable);
    CHECK(r->first_entry == 0);
    CHECK(r->entry_tail_link == kRegistry + 0x804);
    CHECK(r->first_listener == 0);
    CHECK(r->listener_tail_link == kRegistry + 0x80C);
    CHECK(r->next_id == 1);
    for (uint32_t b = 0; b < 256; ++b) {
        CHECK(r->bucket_first[b] == 0);
        CHECK(r->bucket_last_link[b] == kRegistry + 4 + b * 4);
    }
}

TEST_CASE("stage registry: entries get consecutive ids, are found by id, and carry their fields") {
    RegistryFixture f;
    const uint32_t a = st::add_entry(f.registry(), 3, 1, 9, 4);
    const uint32_t b = st::add_entry(f.registry(), 0, 0, 8, 0xFFFFFFFFu);
    CHECK(a == 1);
    CHECK(b == 2);
    CHECK(f.registry()->next_id == 3);
    const st::RegistryEntry* ea = f.entry(a);
    CHECK(ea->bit == 3);
    CHECK(ea->flag == 1);
    CHECK(ea->owner == 9);
    CHECK(ea->group == 4);
    CHECK(ea->active == 1);
    CHECK(ea->first_count == 0);
    CHECK(st::find_entry(f.registry(), 99) == 0);
    // The list and the bucket chain: a then b; ids 1 and 2 are in different buckets.
    CHECK(f.registry()->first_entry == st::find_entry(f.registry(), a));
    CHECK(ea->next == st::find_entry(f.registry(), b));
    CHECK(f.entry(b)->prev_link == st::find_entry(f.registry(), a) + 0x54);
    CHECK(f.registry()->entry_tail_link == st::find_entry(f.registry(), b) + 0x54);
    CHECK(f.registry()->bucket_first[1] == st::find_entry(f.registry(), a));
    CHECK(f.registry()->bucket_last_link[1] == st::find_entry(f.registry(), a) + 0x4C);
}

TEST_CASE("stage registry: set_entry_active and set_entry_position change the entry with that id only") {
    RegistryFixture f;
    const uint32_t a = f.add({1, 2, 3});
    const uint32_t b = f.add({4, 5, 6});
    st::set_entry_active(f.registry(), b, 0);
    CHECK(f.entry(a)->active == 1);
    CHECK(f.entry(b)->active == 0);
    st::set_entry_active(f.registry(), 99, 7);   // no such id: nothing
    CHECK(f.entry(a)->position.x == 1);
    CHECK(f.entry(b)->position.z == 6);
    const uint32_t words[3] = {0x40000000u, 0x40400000u, 0x40800000u};   // 2, 3, 4
    st::set_entry_position(f.registry(), a, words);
    CHECK(f.entry(a)->position.x == 2.0f);
    CHECK(f.entry(a)->position.y == 3.0f);
    CHECK(f.entry(a)->position.z == 4.0f);
    CHECK(f.entry(b)->position.x == 4.0f);
}

TEST_CASE("stage registry: removing an entry mends the list and the bucket and frees it") {
    RegistryFixture f;
    const uint32_t a = st::add_entry(f.registry(), 0, 0, 0, 0);
    const uint32_t b = st::add_entry(f.registry(), 0, 0, 0, 0);
    const uint32_t c = st::add_entry(f.registry(), 0, 0, 0, 0);
    const xmem::GuestAddr aa = st::find_entry(f.registry(), a), ab = st::find_entry(f.registry(), b),
                          ac = st::find_entry(f.registry(), c);
    st::remove_entry(f.registry(), b);   // the middle one
    CHECK(st::find_entry(f.registry(), b) == 0);
    CHECK(f.registry()->first_entry == aa);
    CHECK(f.entry(a)->next == ac);
    CHECK(f.entry(c)->prev_link == aa + 0x54);
    CHECK(game::crt::malloc(sizeof(st::RegistryEntry)) == ab);
    st::remove_entry(f.registry(), c);   // the last one
    CHECK(f.entry(a)->next == 0);
    CHECK(f.registry()->entry_tail_link == aa + 0x54);
    CHECK(f.registry()->bucket_last_link[a & 0xFF] == aa + 0x4C);   // the bucket of id 1
    st::remove_entry(f.registry(), a);   // the only one
    CHECK(f.registry()->first_entry == 0);
    CHECK(f.registry()->entry_tail_link == kRegistry + 0x804);
    st::remove_entry(f.registry(), 99);  // no such id: nothing
}

TEST_CASE("stage registry: clear_listeners empties the listener list and zeroes the entries' counts") {
    RegistryFixture f;
    const uint32_t a = f.add({1, 2, 3});
    f.entry(a)->first_count = 3;
    f.entry(a)->second_count = 2;
    f.make_listener(0, 1);
    st::clear_listeners(f.registry());
    CHECK(f.registry()->first_listener == 0);
    CHECK(f.registry()->listener_tail_link == kRegistry + 0x80C);
    CHECK(f.entry(a)->first_count == 0);
    CHECK(f.entry(a)->second_count == 0);
}

TEST_CASE("stage registry: a listener chooses the entry nearest its line; the choice gets the listener's value") {
    RegistryFixture f;
    f.make_listener(0, 0xABCD);
    const uint32_t far = f.add({10, 0, 2});        // 2 from the line
    const uint32_t near = f.add({20, 0, 0.5f});    // 0.5 from the line
    const uint32_t not_better = f.add({15, 0, 1.2f});
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == near);
    CHECK(f.entry(near)->second_count == 1);
    CHECK(f.entry(near)->second_values[0] == 0xABCD);
    CHECK(f.entry(far)->second_count == 0);
    CHECK(f.entry(not_better)->second_count == 0);
}

TEST_CASE("stage registry: within one unit of the best, the entry nearer along the line wins") {
    {
        RegistryFixture f;
        f.make_listener(0, 7);
        f.add({20, 0, 0.5f});
        const uint32_t nearer_along = f.add({8, 0, 0.4f});   // 0.4 < 0.5, |difference| < 1, 8 < 20
        st::match_listeners(f.registry());
        CHECK(f.listener(0)->chosen == nearer_along);
    }
    {
        RegistryFixture g;
        g.make_listener(0, 7);
        const uint32_t kept = g.add({20, 0, 0.5f});
        g.add({30, 0, 0.4f});                                // 0.4 < 0.5 but farther along: not taken
        st::match_listeners(g.registry());
        CHECK(g.listener(0)->chosen == kept);
    }
}

TEST_CASE("stage registry: the entry chosen last time is taken 10 units nearer") {
    RegistryFixture f;
    f.make_listener(0, 7);
    const uint32_t better = f.add({10, 0, 2});
    const uint32_t previous = f.add({10, 0, 9});          // 9 from the line, 0 with the advantage
    f.listener(0)->chosen = previous;
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == previous);
    (void)better;
}

TEST_CASE("stage registry: entries are skipped when inactive, owned by the listener, outside its mask, group, range, band or cone") {
    RegistryFixture f;
    f.make_listener(0, 5);
    f.listener(0)->mask = 0b101;                     // bits 0 and 2
    f.listener(0)->group_mode = 0;
    f.listener(0)->group = 6;
    const Vector3 good = {10, 0, 0};
    const uint32_t inactive = f.add(good);
    st::set_entry_active(f.registry(), inactive, 0);
    f.add(good, 0, 0, 77);                           // the listener's owner
    f.add(good, 1);                                  // bit 1 is not in the mask
    const uint32_t group6 = f.add(good, 0, 0, 5, 6);   // group 6 equals the listener's: skipped in mode 0
    f.add({0.5f, 0, 0});                             // inside the minimum distance
    f.add({500, 0, 0});                              // beyond the maximum
    f.add({10, 8, 0});                               // above the band
    f.add({10, -8, 0});                              // below it
    f.add({-10, 0, 0});                              // behind the listener
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == 0xFFFFFFFFu);
    // The group mode 1 takes only the same group (the first of the equals wins on the equal distance); mode 0 with
    // another group takes group 6 as well.
    const uint32_t other_group = f.add({10, 0, 1}, 0, 0, 5, 9);   // not group 6: skipped in mode 1
    f.listener(0)->group_mode = 1;
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == group6);
    f.listener(0)->group_mode = 0;
    f.listener(0)->group = 7;
    f.listener(0)->chosen = 0xFFFFFFFFu;
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == group6);
    f.listener(0)->group = 6;   // mode 0, group 6: group6 is skipped now, group 9 is taken
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == other_group);
}

TEST_CASE("stage registry: an entry with the flag set becomes the choice before the tests, even if they fail") {
    RegistryFixture f;
    f.make_listener(0, 5);
    const uint32_t flagged = f.add({500, 0, 0}, 0, 1);   // out of range, flagged
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == flagged);
    CHECK(f.entry(flagged)->second_count == 1);          // and it gets the listener's value
}

TEST_CASE("stage registry: a listener that chooses by id gives its value to the entry it chose before") {
    RegistryFixture f;
    f.make_listener(0, 0x55);
    f.listener(0)->chooses_by_id = 1;
    const uint32_t a = f.add({10, 0, 0});
    const uint32_t b = f.add({12, 0, 0});
    f.listener(0)->chosen = b;
    st::match_listeners(f.registry());
    CHECK(f.listener(0)->chosen == b);
    CHECK(f.entry(b)->first_count == 1);
    CHECK(f.entry(b)->first_values[0] == 0x55);
    CHECK(f.entry(a)->first_count == 0);
    CHECK(f.entry(b)->second_count == 0);               // never the second list in this mode
    // Full lists take no more values.
    f.entry(b)->first_count = 4;
    st::match_listeners(f.registry());
    CHECK(f.entry(b)->first_count == 4);
}
