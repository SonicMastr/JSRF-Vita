// The task manager's sort list around the radix pass (game/src/task/sort_list.cpp, plan M18 T6.5): emptying it
// (0x000129D0), appending a task (0x00012A00), sorting it (0x000131A0: the radix pass at shifts 0, 8, 16 and 24) and
// reading its head (0x000129F0). The draw walk 0x000110A0 and its four siblings call them in that order.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "task_fixture.h"

namespace task = game::task;
using test_support::TaskFixture;
using xmem::GuestAddr;

namespace {

GuestAddr addr(const void* p) {
    return xmem::guest(p);
}

// The node at guest address `node`, as the host pointer the rows take.
task::SortNode* node_at(TaskFixture& f, GuestAddr node) {
    return &f.at<task::SortNode>(node);
}

}  // namespace

TEST_CASE("task sort list: clear empties the list, its last link from the manager pointer, not ECX") {
    TaskFixture f;
    task::TaskManager& m = f.manager();
    m.sort_first = 0x12345678;
    m.sort_last_link = 0x9ABCDEF0;
    m.run_lists[1].last_link = 0x11223344;   // the dword before sort_first
    m.bucket_first[0] = 0x55667788;          // the dword after sort_last_link
    task::clear_sort_list(&m);
    CHECK(m.sort_first == 0u);
    CHECK(m.sort_last_link == TaskFixture::kManager + 0x7FAC);
    CHECK(m.run_lists[1].last_link == 0x11223344u);
    CHECK(m.bucket_first[0] == 0x55667788u);

    // 0x000129DA reads the manager pointer at 0x0022FCE0 for the last link (MOV EAX,[0x22FCE0]; ADD EAX,0x7FAC),
    // whatever object ECX names: a second manager-shaped object gets the game manager's link.
    constexpr GuestAddr kOther = 0x002B0000;   // past the tasks; 0x8840 bytes fit below the fixture's end
    auto& other = f.at<task::TaskManager>(kOther);
    other.sort_first = 0xAAAAAAAA;
    other.sort_last_link = 0xBBBBBBBB;
    task::clear_sort_list(&other);
    CHECK(other.sort_first == 0u);
    CHECK(other.sort_last_link == TaskFixture::kManager + 0x7FAC);
}

TEST_CASE("task sort list: append links each task at the end through its +0x40, cleared first") {
    TaskFixture f;
    task::TaskManager& m = f.manager();
    task::clear_sort_list(&m);
    const GuestAddr a = TaskFixture::node(1), b = TaskFixture::node(2), c = TaskFixture::node(3, 1);
    // Stale links, which the append clears (0x00012A07: MOV [EAX],0 before the node is linked in).
    f.set_next(a, 0xDEADBEEF);
    f.set_next(b, 0xDEADBEEF);
    f.set_next(c, 0xDEADBEEF);
    task::append_sorted(&m, node_at(f, a));
    CHECK(m.sort_first == a);
    CHECK(f.next_of(a) == 0u);
    CHECK(m.sort_last_link == a + 0x40);
    task::append_sorted(&m, node_at(f, b));
    task::append_sorted(&m, node_at(f, c));   // an odd address: the link is written as bytes
    CHECK(f.sort_list() == std::vector<GuestAddr>{a, b, c});
    CHECK(f.next_of(c) == 0u);
    CHECK(m.sort_last_link == c + 0x40);
}

TEST_CASE("task sort list: appending the last node again links it to itself, as the original's order does") {
    // 0x00012A00 clears the node's link, then stores the node through the old last link, which is that same link.
    TaskFixture f;
    task::TaskManager& m = f.manager();
    task::clear_sort_list(&m);
    const GuestAddr a = TaskFixture::node(1);
    task::append_sorted(&m, node_at(f, a));
    task::append_sorted(&m, node_at(f, a));
    CHECK(f.next_of(a) == a);
    CHECK(m.sort_last_link == a + 0x40);
    CHECK(m.sort_first == a);
}

TEST_CASE("task sort list: sort runs the radix pass at shifts 0, 8, 16 and 24: descending by key, stable") {
    TaskFixture f;
    task::TaskManager& m = f.manager();
    task::clear_sort_list(&m);
    // Keys the draw walk makes from a float (0x0001110C-0x00011122): the bits with the sign set when it is not below
    // 0, else the bits negated; and repeats, which keep their order.
    const std::vector<uint32_t> keys = {0x3F800000u | 0x80000000u, 0u - 0xBF800000u, 0x80000000u,
                                        0x40000000u | 0x80000000u, 0x80000000u,       0u - 0xC0000000u,
                                        0x3F800000u | 0x80000000u};
    std::vector<GuestAddr> nodes;
    for (uint32_t i = 0; i < keys.size(); ++i) {
        nodes.push_back(TaskFixture::node(i + 1, i % 4));
        f.set_key(nodes.back(), keys[i]);
        task::append_sorted(&m, node_at(f, nodes.back()));
    }
    task::sort_descending(&m);
    std::vector<size_t> order(nodes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return keys[x] > keys[y]; });
    std::vector<GuestAddr> expected;
    for (size_t i : order) expected.push_back(nodes[i]);
    CHECK(f.sort_list() == expected);
    CHECK(f.next_of(expected.back()) == 0u);
    CHECK(m.sort_last_link == expected.back() + 0x40);
    // The last pass (shift 24) leaves the buckets of the keys' top bytes: 0xBF holds the key of 1.0 (0xBF800000) and
    // its repeat, in their order.
    CHECK(m.bucket_first[0xBF] == nodes[0]);
    CHECK(m.bucket_last_link[0xBF] == nodes[6] + 0x40);
}

TEST_CASE("task sort list: sorting an empty list leaves it empty") {
    TaskFixture f;
    task::TaskManager& m = f.manager();
    task::clear_sort_list(&m);
    task::sort_descending(&m);
    CHECK(m.sort_first == 0u);
    CHECK(m.sort_last_link == addr(&m.sort_first));
}

TEST_CASE("task sort list: first_sorted reads the head (+0x7FAC) of the object ECX names") {
    TaskFixture f;
    task::TaskManager& m = f.manager();
    m.sort_first = 0x00291234;
    CHECK(task::first_sorted(&m) == 0x00291234u);
    m.sort_first = 0;
    CHECK(task::first_sorted(&m) == 0u);
}
