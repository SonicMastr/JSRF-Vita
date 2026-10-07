// The spot group (game/src/graffiti/spot_group.cpp: 0x0003ED40, 0x0003FE00, 0x0003EDA0, 0x0003EDF0) and the spot task's
// destructors (game/src/graffiti/spot_task_lifecycle.cpp: 0x0003F760, 0x0003FEA0).
#include <doctest/doctest.h>

#include <cstdint>

#include "crt/malloc.h"
#include "graffiti/graffiti.h"
#include "graffiti_world_fixture.h"

namespace g = game::graffiti;
namespace task = game::task;
using test_support::GraffitiWorldFixture;

namespace {

// `self` as the only root task: what 0x00011000 unlinks.
void make_lone_root(GraffitiWorldFixture& f, xmem::GuestAddr self) {
    f.manager().first_root = xmem::GuestPtr<task::Task>::at(self);
    f.manager().task_count = 1;
}

}  // namespace

TEST_CASE("graffiti: the spot group's destructor frees its member table and destroys the task") {
    GraffitiWorldFixture f;
    const xmem::GuestAddr address = GraffitiWorldFixture::task_address(0);
    g::SpotGroup& group = f.at<g::SpotGroup>(address);
    group.task.vtable = 0x12345678;
    group.members = game::crt::malloc(0x20);
    group.member_count = 4;
    make_lone_root(f, address);
    g::destroy_spot_group(&group);
    CHECK(group.task.vtable == task::kTaskVtable);   // the root destructor's vtable comes last
    CHECK(f.manager().task_count == 0u);
    CHECK(f.manager().first_root.address() == 0u);
    CHECK(f.heap_empty());
    CHECK(group.members != 0u);   // left as it was
}

TEST_CASE("graffiti: the spot group's destructor with no member table frees nothing") {
    GraffitiWorldFixture f;
    const xmem::GuestAddr address = GraffitiWorldFixture::task_address(0);
    const xmem::GuestAddr other = game::crt::malloc(0x20);
    g::SpotGroup& group = f.at<g::SpotGroup>(address);
    make_lone_root(f, address);
    g::destroy_spot_group(&group);
    CHECK(f.manager().task_count == 0u);
    CHECK(!f.heap_empty());
    game::crt::free(other);
    CHECK(f.heap_empty());
}

TEST_CASE("graffiti: the spot group's deleting destructor frees the group only with bit 0 of its flags") {
    GraffitiWorldFixture f;
    for (uint32_t flags : {0u, 2u, 1u, 3u}) {
        const xmem::GuestAddr address = game::crt::malloc(0x58);
        g::SpotGroup* group = xmem::host<g::SpotGroup>(address);
        group->members = game::crt::malloc(0x10);
        make_lone_root(f, address);
        CHECK(g::delete_spot_group(group, flags) == group);
        CHECK(f.manager().task_count == 0u);
        if (flags & 1) {
            CHECK(f.heap_empty());
        } else {
            CHECK(!f.heap_empty());
            game::crt::free(address);
        }
    }
}

namespace {

// A group at task 0 with members of every kind; spot tasks 1, 2 and 4 are registered under ids 0x101, 0x102 and 0x104
// (task 3's id, 0x103, is not).
struct Group {
    GraffitiWorldFixture f;
    g::SpotGroup& group;
    static constexpr xmem::GuestAddr kMembers = GraffitiWorldFixture::kData;

    Group() : group(f.at<g::SpotGroup>(GraffitiWorldFixture::task_address(0))) {
        f.register_task(0, 0x100);
        for (uint32_t n : {1u, 2u, 4u}) f.register_task(n, int32_t(0x100 + n));
        const g::GroupMember members[] = {{0, 0x101}, {1, 0x102}, {0, 0x103}, {0, 0x104}, {0, -1}};
        for (uint32_t i = 0; i < 5; ++i) f.at<g::GroupMember>(kMembers + i * 8) = members[i];
        group.members = kMembers;
        group.member_count = 5;
        for (uint32_t n : {1u, 2u, 3u, 4u}) value(n) = 0xEEEEEEEE;
    }
    uint32_t& value(uint32_t n) { return f.at<uint32_t>(GraffitiWorldFixture::task_address(n) + 0x60); }
};

}  // namespace

TEST_CASE("graffiti: a group's value goes to the spot tasks (kind 0) of its members that the manager finds") {
    Group s;
    g::set_group_value(&s.group, 0x00C0FFEE);
    CHECK(s.value(1) == 0x00C0FFEEu);
    CHECK(s.value(2) == 0xEEEEEEEEu);   // kind 1
    CHECK(s.value(3) == 0xEEEEEEEEu);   // id 0x103 is not registered
    CHECK(s.value(4) == 0x00C0FFEEu);
}

TEST_CASE("graffiti: a group with no members sets nothing") {
    Group s;
    s.group.member_count = 0;
    g::set_group_value(&s.group, 7);
    CHECK(s.value(1) == 0xEEEEEEEEu);
}

TEST_CASE("graffiti: setting a group's value by its id finds the group first, and nothing happens without one") {
    Group s;
    g::set_group_value_by_id(0x105, 7);   // no such task
    CHECK(s.value(1) == 0xEEEEEEEEu);
    g::set_group_value_by_id(-1, 7);
    CHECK(s.value(1) == 0xEEEEEEEEu);
    g::set_group_value_by_id(0x100, 9);
    CHECK(s.value(1) == 9u);
    CHECK(s.value(4) == 9u);
}

namespace {

// A spot task at task 1 (a lone root task) whose spot is made by make_spot from a small definition, and task 0xE8 at
// task 2 with one chained child at task 3 (chain_id 5, chain_state 1).
struct SpotTaskWorld {
    GraffitiWorldFixture f;
    uint32_t stage = 0;
    uint32_t key = 0;

    explicit SpotTaskWorld(xmem::GuestAddr address) {
        stage = f.stage_id(1, 1, 2);
        game::matrix::Matrix& m = f.current();
        m.m[0][0] = m.m[1][1] = m.m[2][2] = m.m[3][3] = 1.0f;
        g::SpotDefinition& d = f.at<g::SpotDefinition>(GraffitiWorldFixture::kData);
        key = g::make_spot(&f.registry(), &d, stage, 4, 0, 0.0f, 0, 0, 0);
        g::find_spot(&f.registry(), key)->marks = 0x77;
        g::SpotTask& t = spot_task(address);
        t.spot_key = key;
        t.chain_id = -1;
        make_lone_root(f, address);

        task::Task& owner = f.at<task::Task>(f.register_task(2, g::kChainOwnerTask));
        task::ChainedTask& child = f.at<task::ChainedTask>(GraffitiWorldFixture::task_address(3));
        owner.first_child = xmem::GuestPtr<task::Task>::at(GraffitiWorldFixture::task_address(3));
        child.chain_id = 5;
        child.next_chain_id = 0;
        child.chain_state = 1;
    }
    g::SpotTask& spot_task(xmem::GuestAddr address) { return f.at<g::SpotTask>(address); }
    uint32_t chain_state() { return f.at<task::ChainedTask>(GraffitiWorldFixture::task_address(3)).chain_state; }
};

}  // namespace

TEST_CASE("graffiti: the spot task's destructor removes its spot, saving the marks, and destroys the task") {
    const xmem::GuestAddr address = GraffitiWorldFixture::task_address(1);
    SpotTaskWorld w(address);
    g::destroy_spot_task(&w.spot_task(address));
    CHECK(g::find_spot(&w.f.registry(), w.key) == nullptr);
    CHECK(w.f.stage_slot(2, 4, 0) == 0x77u);
    CHECK(w.f.heap_empty());
    CHECK(w.spot_task(address).task.vtable == task::kTaskVtable);
    CHECK(w.f.manager().task_count == 0u);
    CHECK(w.chain_state() == 1u);   // chain_id -1: no chain
}

TEST_CASE("graffiti: a spot task with a chain id clears the chain of task 0xE8's children, when that task exists") {
    const xmem::GuestAddr address = GraffitiWorldFixture::task_address(1);
    SpotTaskWorld w(address);
    w.spot_task(address).chain_id = 5;
    g::destroy_spot_task(&w.spot_task(address));
    CHECK(w.chain_state() == 0u);
}

TEST_CASE("graffiti: a spot task with a chain id clears nothing when task 0xE8 does not exist") {
    const xmem::GuestAddr address = GraffitiWorldFixture::task_address(1);
    SpotTaskWorld w(address);
    w.f.manager().tasks[g::kChainOwnerTask] = xmem::GuestPtr<task::Task>::at(0);
    w.spot_task(address).chain_id = 5;
    g::destroy_spot_task(&w.spot_task(address));
    CHECK(w.chain_state() == 1u);
    CHECK(w.f.heap_empty());
}

TEST_CASE("graffiti: the spot task's deleting destructor frees the task only with bit 0 of its flags") {
    for (uint32_t flags : {0u, 1u}) {
        SpotTaskWorld w(GraffitiWorldFixture::task_address(1));   // one fixture at a time: each pass ends with its own
        const xmem::GuestAddr address = game::crt::malloc(0x190);
        g::SpotTask& t = w.spot_task(address);
        t.spot_key = w.key;
        t.chain_id = -1;
        make_lone_root(w.f, address);
        CHECK(g::delete_spot_task(&t, flags) == &t);
        CHECK(g::find_spot(&w.f.registry(), w.key) == nullptr);
        if (flags & 1) {
            CHECK(w.f.heap_empty());
        } else {
            CHECK(!w.f.heap_empty());
            game::crt::free(address);
            CHECK(w.f.heap_empty());
        }
    }
}
