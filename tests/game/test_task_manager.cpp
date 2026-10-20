// The task manager's methods and killing tasks (game/src/task/manager.cpp, kill.cpp): the run lists (0x000127F0,
// 0x00012840), the task table (0x00012870, 0x00012890, 0x000128C0), the values (0x000127C0), and kill (0x00011BE0)
// and kill_list (0x00011C20), and the sort list's radix pass (0x00012A20).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "task_fixture.h"

namespace task = game::task;
using task::Task;
using test_support::TaskFixture;

namespace {

xmem::GuestAddr addr(const void* p) {
    return xmem::guest(p);
}

// Schedules tasks 1..n (flags 0: run list 1) and returns the list's tasks.
void schedule_tasks(TaskFixture& f, std::initializer_list<uint32_t> tasks) {
    for (uint32_t n : tasks) task::schedule(&f.manager(), f.task(n));
}

}  // namespace

TEST_CASE("task manager: schedule appends to the run list the task's bit 0 picks") {
    TaskFixture f;
    f.task(3)->flags = 0x00000001;   // run list 0
    schedule_tasks(f, {1, 2, 3});
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(1), TaskFixture::address(2)});
    CHECK(f.run_list(0) == std::vector<xmem::GuestAddr>{TaskFixture::address(3)});
    task::RunList& list = f.manager().run_lists[1];
    // The second task's link is the first's run_next; the list's last_link is the second's run_next.
    CHECK(f.task(1)->run_link == addr(&list.first));
    CHECK(f.task(2)->run_link == addr(&f.task(1)->run_next));
    CHECK(f.task(2)->run_list_last == addr(&list.last_link));
    CHECK(list.last_link == addr(&f.task(2)->run_next));
    CHECK(f.task(2)->run_next.address() == 0u);
}

TEST_CASE("task manager: schedule of an unscheduled task (bit 30) clears its run-list links only") {
    TaskFixture f;
    Task* t = f.task(1);
    t->flags = 0x40000001;
    t->run_next = xmem::GuestPtr<Task>::at(0x11111111);
    t->run_link = 0x22222222;
    t->run_list_last = 0x33333333;
    task::schedule(&f.manager(), t);
    CHECK(t->run_next.address() == 0u);
    CHECK(t->run_link == 0u);
    CHECK(t->run_list_last == 0u);
    CHECK(f.run_list(0).empty());
    CHECK(f.manager().run_lists[0].last_link == addr(&f.manager().run_lists[0].first));
}

TEST_CASE("task manager: unschedule takes a task off the start, the middle or the end of its run list") {
    TaskFixture f;
    schedule_tasks(f, {1, 2, 3, 4});
    task::RunList& list = f.manager().run_lists[1];

    task::unschedule(&f.manager(), f.task(2));   // middle: the next one takes over its link
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(1), TaskFixture::address(3),
                                                        TaskFixture::address(4)});
    CHECK(f.task(3)->run_link == addr(&f.task(1)->run_next));
    CHECK(f.task(2)->run_list_last == addr(&list.last_link));   // its own links stay

    task::unschedule(&f.manager(), f.task(4));   // last: the list's last_link moves back
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(1), TaskFixture::address(3)});
    CHECK(list.last_link == addr(&f.task(3)->run_next));

    task::unschedule(&f.manager(), f.task(1));   // first: the list's first moves on
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(3)});
    CHECK(f.task(3)->run_link == addr(&list.first));

    task::unschedule(&f.manager(), f.task(3));   // the only one: the list is empty again
    CHECK(f.run_list(1).empty());
    CHECK(list.last_link == addr(&list.first));
}

TEST_CASE("task manager: unschedule of a task on no run list changes nothing") {
    TaskFixture f;
    Task* t = f.task(1);
    t->run_list_last = 0;
    t->run_link = TaskFixture::address(5);
    t->run_next = xmem::GuestPtr<Task>::at(TaskFixture::address(6));
    f.task(5)->vtable = 0x12345678;
    task::unschedule(&f.manager(), t);
    CHECK(f.task(5)->vtable == 0x12345678u);
    CHECK(f.task(6)->run_link == 0u);
}

TEST_CASE("task manager: the task table by id: register within 0..0x1DF3, unregister and find from 0 up") {
    TaskFixture f;
    task::TaskManager* m = &f.manager();
    task::register_task(m, 0, f.task(1));
    task::register_task(m, 0x1DF3, f.task(2));
    task::register_task(m, 0x1DF4, f.task(3));   // values[0]: not written
    task::register_task(m, -1, f.task(3));       // the dword before the table: not written
    CHECK(m->tasks[0].address() == TaskFixture::address(1));
    CHECK(m->tasks[0x1DF3].address() == TaskFixture::address(2));
    CHECK(m->values[0] == 0u);
    CHECK(f.dword(TaskFixture::kManager + 0x94) == 0u);

    CHECK(task::find_task(m, 0) == f.task(1));
    CHECK(task::find_task(m, 0x1DF3) == f.task(2));
    CHECK(task::find_task(m, 5) == nullptr);   // an empty slot
    CHECK(task::find_task(m, -1) == nullptr);
    m->values[0] = TaskFixture::address(4);
    CHECK(task::find_task(m, 0x1DF4) == f.task(4));   // no upper bound: the first value

    task::unregister_task(m, 0);
    CHECK(m->tasks[0].address() == 0u);
    task::unregister_task(m, 0x1DF4);   // no upper bound either
    CHECK(m->values[0] == 0u);
    f.at<uint32_t>(TaskFixture::kManager + 0x94) = 0x99;
    task::unregister_task(m, -1);       // below 0: not written
    CHECK(f.dword(TaskFixture::kManager + 0x94) == 0x99u);
}

TEST_CASE("task manager: set_value stores by index with no bounds and returns the value") {
    TaskFixture f;
    task::TaskManager* m = &f.manager();
    CHECK(task::set_value(m, 0x1C3, 0xDEADBEEF) == 0xDEADBEEFu);
    CHECK(f.dword(TaskFixture::kManager + 0x7868 + 0x1C3 * 4) == 0xDEADBEEFu);
    CHECK(task::set_value(m, 0, 7) == 7u);
    CHECK(m->values[0] == 7u);
    task::set_value(m, -1, 0x55);   // the last task slot
    CHECK(m->tasks[0x1DF3].address() == 0x55u);
    task::set_value(m, 0x1CD, 0x66);   // run list 0's first
    CHECK(m->run_lists[0].first.address() == 0x66u);
}

TEST_CASE("task kill: marks the task, takes it off its run list and clears its slot, once") {
    TaskFixture f;
    schedule_tasks(f, {1, 2});
    Task* t = f.task(1);
    t->id = 0x40;
    f.manager().tasks[0x40] = xmem::GuestPtr<Task>::from(t);
    t->flags = 0x00000100;
    task::kill(t);
    CHECK(t->flags == 0x80000100u);
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(2)});
    CHECK(f.manager().tasks[0x40].address() == 0u);

    // Killed already: nothing happens, even when the task is back in its slot and on a list.
    Task* u = f.task(2);
    u->id = 0x41;
    u->flags = 0x80000000;
    f.manager().tasks[0x41] = xmem::GuestPtr<Task>::from(u);
    task::kill(u);
    CHECK(u->flags == 0x80000000u);
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(2)});
    CHECK(f.manager().tasks[0x41].address() == TaskFixture::address(2));
}

TEST_CASE("task kill_list: kills the siblings from the first on and all their descendants") {
    TaskFixture f;
    // a -> b -> c as siblings; a has the child d; b (already killed) has the children e -> g; e has the child h.
    Task* a = f.task(1);
    Task* b = f.task(2);
    Task* c = f.task(3);
    Task* d = f.task(4);
    Task* e = f.task(5);
    Task* g = f.task(6);
    Task* h = f.task(7);
    Task* before = f.task(8);   // a sibling before a: not killed
    f.link_siblings({before, a, b, c}, 0);
    f.link_siblings({d}, TaskFixture::address(1));
    f.link_siblings({e, g}, TaskFixture::address(2));
    f.link_siblings({h}, TaskFixture::address(5));
    a->first_child = xmem::GuestPtr<Task>::from(d);
    b->first_child = xmem::GuestPtr<Task>::from(e);
    e->first_child = xmem::GuestPtr<Task>::from(h);
    uint32_t id = 0x10;
    for (Task* t : {a, b, c, d, e, g, h, before}) {
        t->id = int32_t(id);
        f.manager().tasks[id++] = xmem::GuestPtr<Task>::from(t);
        task::schedule(&f.manager(), t);
    }
    b->flags = 0x80000000;   // killed already: it stays where it is, but its children are still killed

    task::kill_list(a);

    for (Task* t : {a, c, d, e, g, h}) {
        CHECK((t->flags & 0x80000000u) != 0);
        CHECK(f.manager().tasks[t->id].address() == 0u);
    }
    CHECK(before->flags == 0u);
    CHECK(f.manager().tasks[before->id].address() == TaskFixture::address(8));
    CHECK(f.manager().tasks[b->id].address() == TaskFixture::address(2));
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(2), TaskFixture::address(8)});

    task::kill_list(nullptr);   // an empty list: nothing to do
}

// --- The sort list's radix pass (0x00012A20) ---

namespace {

using xmem::GuestAddr;

// The bucket of `key` for the pass's `shift`: SHR EAX,CL takes CL's low five bits (0x00012A59), then AND EAX,0xFF.
uint32_t bucket_of(uint32_t key, uint32_t shift) {
    return (key >> (shift & 31u)) & 0xFFu;
}

// Gives each node its key and makes them the sort list in this order.
void make_keyed_list(TaskFixture& f, const std::vector<GuestAddr>& nodes, const std::vector<uint32_t>& keys) {
    REQUIRE(nodes.size() == keys.size());
    for (size_t i = 0; i < nodes.size(); ++i) f.set_key(nodes[i], keys[i]);
    f.make_sort_list(nodes);
}

// Checks everything the pass leaves, for `nodes` (the list before the pass, with their keys) and `shift`:
// - the sort list is `expected`, each node's sort_next names the next and the last's is 0;
// - sort_last_link is the last node's sort_next, or &sort_first for an empty list;
// - each bucket holds its nodes in list order: bucket_first is its first node (0 when empty) and bucket_last_link its
//   last node's sort_next (&bucket_first[b] when empty).
void check_pass(TaskFixture& f, const std::vector<GuestAddr>& nodes, const std::vector<uint32_t>& keys, uint32_t shift,
                const std::vector<GuestAddr>& expected) {
    const task::TaskManager& m = f.manager();
    CHECK(f.sort_list() == expected);
    for (size_t i = 0; i < expected.size(); ++i)
        CHECK(f.next_of(expected[i]) == (i + 1 < expected.size() ? expected[i + 1] : 0u));
    CHECK(m.sort_last_link == (expected.empty() ? addr(&m.sort_first) : expected.back() + TaskFixture::kSortNext));

    for (uint32_t b = 0; b < task::kSortBuckets; ++b) {
        GuestAddr first = 0, last = 0;
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (bucket_of(keys[i], shift) != b) continue;
            if (first == 0) first = nodes[i];
            last = nodes[i];
        }
        CHECK(m.bucket_first[b] == first);
        CHECK(m.bucket_last_link[b] == (first == 0 ? addr(&m.bucket_first[b]) : last + TaskFixture::kSortNext));
    }
}

// Fills the buckets and the dwords around the sort list's fields with a pattern, which the pass must reset (the
// buckets) or leave alone (run list 1's last_link before them, and +0x87B4 after them).
void scribble_buckets(TaskFixture& f) {
    task::TaskManager& m = f.manager();
    for (uint32_t b = 0; b < task::kSortBuckets; ++b) {
        m.bucket_first[b] = 0xCDCD0000 + b;
        m.bucket_last_link[b] = 0xABAB0000 + b;
    }
    m.run_lists[1].last_link = 0x11223344;
    std::memset(m.unknown_0x87B4, 0x5A, sizeof m.unknown_0x87B4);
}

void check_neighbours_untouched(TaskFixture& f) {
    CHECK(f.manager().run_lists[1].last_link == 0x11223344u);
    for (uint8_t byte : f.manager().unknown_0x87B4) CHECK(byte == 0x5A);
}

}  // namespace

TEST_CASE("task radix pass: the manager's sort-list fields lie where 0x00012A20 addresses them") {
    TaskFixture f;
    const task::TaskManager& m = f.manager();
    CHECK(addr(&m.sort_first) == TaskFixture::kManager + 0x7FAC);
    CHECK(addr(&m.sort_last_link) == TaskFixture::kManager + 0x7FB0);
    CHECK(addr(&m.bucket_first[0]) == TaskFixture::kManager + 0x7FB4);
    CHECK(addr(&m.bucket_last_link[0]) == TaskFixture::kManager + 0x83B4);
    CHECK(addr(&m.bucket_last_link[255]) == TaskFixture::kManager + 0x87B0);
    CHECK(addr(&m.first_root) == TaskFixture::kManager + 0x87DC);
}

TEST_CASE("task radix pass: an empty list empties every bucket and the sort list") {
    TaskFixture f;
    f.make_sort_list({});
    scribble_buckets(f);
    task::radix_pass_descending(&f.manager(), 0);
    check_pass(f, {}, {}, 0, {});
    check_neighbours_untouched(f);
}

TEST_CASE("task radix pass: one node goes into its bucket and back as the whole list") {
    TaskFixture f;
    const std::vector<GuestAddr> nodes = {TaskFixture::node(1)};
    const std::vector<uint32_t> keys = {0x12345678};
    make_keyed_list(f, nodes, keys);
    scribble_buckets(f);
    task::radix_pass_descending(&f.manager(), 8);   // bucket 0x56
    check_pass(f, nodes, keys, 8, nodes);
    CHECK(f.manager().bucket_first[0x56] == TaskFixture::node(1));
    CHECK(f.manager().bucket_last_link[0x56] == TaskFixture::node(1) + 0x40);
    check_neighbours_untouched(f);
}

TEST_CASE("task radix pass: higher buckets come first, and equal keys keep their order (stable)") {
    TaskFixture f;
    // a(5) b(7) c(5) d(7) e(5) g(0) h(0xFF)
    const std::vector<GuestAddr> nodes = {TaskFixture::node(1), TaskFixture::node(2), TaskFixture::node(3),
                                          TaskFixture::node(4), TaskFixture::node(5), TaskFixture::node(6),
                                          TaskFixture::node(7)};
    const std::vector<uint32_t> keys = {5, 7, 5, 7, 5, 0, 0xFF};
    make_keyed_list(f, nodes, keys);
    task::radix_pass_descending(&f.manager(), 0);
    const std::vector<GuestAddr> expected = {nodes[6], nodes[1], nodes[3], nodes[0], nodes[2], nodes[4], nodes[5]};
    check_pass(f, nodes, keys, 0, expected);
}

TEST_CASE("task radix pass: only the byte at the shift counts, not the bytes above or below it") {
    TaskFixture f;
    const std::vector<GuestAddr> nodes = {TaskFixture::node(1), TaskFixture::node(2), TaskFixture::node(3),
                                          TaskFixture::node(4)};
    const std::vector<uint32_t> keys = {0xFF000101, 0x00000103, 0x11111102, 0x7FFFFF01};
    make_keyed_list(f, nodes, keys);
    task::radix_pass_descending(&f.manager(), 0);
    check_pass(f, nodes, keys, 0, {nodes[1], nodes[2], nodes[0], nodes[3]});

    // Shift 8: the second byte (0x01 for all but the last's 0xFF), whatever the bytes below and above it.
    const std::vector<uint32_t> keys8 = {0xFF0001FF, 0x00000100, 0x1111017F, 0x7FFFFF01};
    make_keyed_list(f, nodes, keys8);
    task::radix_pass_descending(&f.manager(), 8);
    check_pass(f, nodes, keys8, 8, {nodes[3], nodes[0], nodes[1], nodes[2]});
}

TEST_CASE("task radix pass: shifts 0, 8, 16 and 24 pick the key's four bytes") {
    for (const uint32_t shift : {0u, 8u, 16u, 24u}) {
        CAPTURE(shift);
        TaskFixture f;
        const std::vector<GuestAddr> nodes = {TaskFixture::node(1), TaskFixture::node(2)};
        // Node 1's byte at the shift is 0x10 and node 2's 0x20, so node 2 comes first; every other byte of node 1 is
        // 0xFF and of node 2 is 0, which would order them the other way.
        const std::vector<uint32_t> keys = {~(0xEFu << shift), 0x20u << shift};
        make_keyed_list(f, nodes, keys);
        task::radix_pass_descending(&f.manager(), shift);
        CHECK(f.manager().bucket_first[0x10] == nodes[0]);
        CHECK(f.manager().bucket_first[0x20] == nodes[1]);
        check_pass(f, nodes, keys, shift, {nodes[1], nodes[0]});
    }
}

TEST_CASE("task radix pass: the shift count is masked to five bits, as x86's SHR masks CL") {
    struct Case {
        uint32_t shift;
        std::vector<uint32_t> order;   // the nodes' indices after the pass
    };
    // Keys 0x80000000, 0x1FE and 3. Count 0: buckets 0x00, 0xFE, 0x03. Count 1: 0x00, 0xFF, 0x01. Count 31: 1, 0, 0.
    const Case cases[] = {{32, {1, 2, 0}}, {33, {1, 2, 0}}, {0x80000000u, {1, 2, 0}}, {0xFFFFFFFFu, {0, 1, 2}}};
    for (const Case& c : cases) {
        CAPTURE(c.shift);
        TaskFixture f;
        const std::vector<GuestAddr> nodes = {TaskFixture::node(1), TaskFixture::node(2), TaskFixture::node(3)};
        const std::vector<uint32_t> keys = {0x80000000, 0x000001FE, 0x00000003};
        make_keyed_list(f, nodes, keys);
        task::radix_pass_descending(&f.manager(), c.shift);
        std::vector<GuestAddr> expected;
        for (uint32_t i : c.order) expected.push_back(nodes[i]);
        check_pass(f, nodes, keys, c.shift, expected);
    }
    // Spelled out for count 1 (33) and 31 (0xFFFFFFFF): the buckets a count of 33 or 0x1F would not give unmasked.
    TaskFixture f;
    const std::vector<GuestAddr> nodes = {TaskFixture::node(1), TaskFixture::node(2)};
    make_keyed_list(f, nodes, {0x80000000, 0x000001FE});
    task::radix_pass_descending(&f.manager(), 33);
    CHECK(f.manager().bucket_first[0xFF] == nodes[1]);
    CHECK(f.manager().bucket_first[0x00] == nodes[0]);
    make_keyed_list(f, nodes, {0x80000000, 0x000001FE});
    task::radix_pass_descending(&f.manager(), 0xFFFFFFFFu);
    CHECK(f.manager().bucket_first[0x01] == nodes[0]);
    CHECK(f.manager().bucket_first[0x00] == nodes[1]);
}

TEST_CASE("task radix pass: nodes at odd addresses are read and linked as bytes") {
    TaskFixture f;
    const std::vector<GuestAddr> nodes = {TaskFixture::node(1, 1), TaskFixture::node(2, 2), TaskFixture::node(3, 3),
                                          TaskFixture::node(4, 1)};
    const std::vector<uint32_t> keys = {0x10, 0x30, 0x20, 0x30};
    make_keyed_list(f, nodes, keys);
    task::radix_pass_descending(&f.manager(), 0);
    check_pass(f, nodes, keys, 0, {nodes[1], nodes[3], nodes[2], nodes[0]});
    CHECK(f.manager().bucket_last_link[0x30] == TaskFixture::node(4, 1) + 0x40);
}

TEST_CASE("task radix pass: passes at 0, 8, 16 and 24 sort the list by key, descending and stable") {
    TaskFixture f;
    // 200 nodes at mixed alignments, with keys from a fixed generator that share many bytes and whole keys.
    std::vector<GuestAddr> nodes;
    std::vector<uint32_t> keys;
    uint32_t state = 0x2545F491;
    for (uint32_t n = 0; n < 200; ++n) {
        state = state * 1664525u + 1013904223u;   // the LCG of Numerical Recipes
        nodes.push_back(TaskFixture::node(n, n % 4));
        keys.push_back((state & 0xF0F0F0F0u) | ((state >> 28) & 0x3u));
    }
    make_keyed_list(f, nodes, keys);
    for (const uint32_t shift : {0u, 8u, 16u, 24u}) task::radix_pass_descending(&f.manager(), shift);

    std::vector<size_t> order(nodes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return keys[a] > keys[b]; });
    std::vector<GuestAddr> expected;
    for (size_t i : order) expected.push_back(nodes[i]);
    CHECK(f.sort_list() == expected);
    CHECK(f.next_of(expected.back()) == 0u);
    CHECK(f.manager().sort_last_link == expected.back() + 0x40);
}

namespace {
int g_run_list_hooks = 0;
void count_run_list_hook() { ++g_run_list_hooks; }
}  // namespace

TEST_CASE("M19-D4: with a run-list hook set, schedule and unschedule call it first, every time") {
    TaskFixture f;
    g_run_list_hooks = 0;
    task::set_run_list_hook(&count_run_list_hook);
    schedule_tasks(f, {1, 2});
    CHECK(g_run_list_hooks == 2);
    task::unschedule(&f.manager(), f.task(1));
    CHECK(g_run_list_hooks == 3);
    task::unschedule(&f.manager(), f.task(3));   // on no list: the hook still runs, before the check
    CHECK(g_run_list_hooks == 4);
    task::set_run_list_hook(nullptr);
    schedule_tasks(f, {3});
    CHECK(g_run_list_hooks == 4);
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(2), TaskFixture::address(3)});
}
