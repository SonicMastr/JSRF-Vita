// The A/B footprints of the task system's, the collision world's, the drawing objects', animation time's, the seeded
// generator's and decimal digits' rows (game/hybrid/src/footprints_support.cpp and the templates of footprints.h): each
// names what its function writes outside the game globals, read from guest memory before the original runs.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>
#include <vector>

#include "../game/matrix_fixture.h"
#include "../game/task_fixture.h"
#include "collision/collision.h"
#include "game/hybrid/replacements.h"

using test_support::TaskFixture;
namespace task = game::task;
using task::Task;

namespace {

game::Footprint footprint_of(const char* name, uint32_t ecx, std::initializer_list<uint32_t> stack) {
    const game::Replacement* row = game::find_replacement(name);
    REQUIRE_MESSAGE(row, name);
    REQUIRE_MESSAGE(row->footprint, name, " has no footprint");
    game::Footprint out;
    row->footprint(game::FootprintCall{ecx, 0, stack.begin(), uint32_t(stack.size())}, out);
    return out;
}

void check_region(const game::Footprint& f, uint32_t index, uint32_t address, uint32_t size) {
    REQUIRE(f.count > index);
    CHECK(f.regions[index].address == address);
    CHECK(f.regions[index].size == size);
}

xmem::GuestAddr addr(const void* p) {
    return xmem::guest(p);
}

constexpr uint32_t kManagerBytes = 0x8840;

}  // namespace

TEST_CASE("support footprints: destroy names the task, its siblings, its parent and the manager") {
    TaskFixture f;
    f.link_siblings({f.task(1), f.task(2), f.task(3)}, TaskFixture::address(0));
    const game::Footprint fp = footprint_of("task::destroy", TaskFixture::address(2), {});
    CHECK(fp.count == 5);
    check_region(fp, 0, TaskFixture::address(2), 0x40);
    check_region(fp, 1, TaskFixture::address(3), 0x40);   // next
    check_region(fp, 2, TaskFixture::address(1), 0x40);   // previous
    check_region(fp, 3, TaskFixture::address(0), 0x40);   // parent
    check_region(fp, 4, TaskFixture::kManager, kManagerBytes);
    CHECK(footprint_of("task::destroy", TaskFixture::address(5), {}).count == 2);   // alone: itself and the manager
}

TEST_CASE("support footprints: append_sibling names the task and the last sibling of the list") {
    TaskFixture f;
    f.link_siblings({f.task(1), f.task(2), f.task(3)}, 0);
    const game::Footprint fp =
        footprint_of("task::append_sibling", TaskFixture::address(4), {TaskFixture::address(1), TaskFixture::address(0)});
    CHECK(fp.count == 2);
    check_region(fp, 0, TaskFixture::address(4), 0x40);
    check_region(fp, 1, TaskFixture::address(3), 0x40);
}

TEST_CASE("support footprints: attach and construct name the new parent, its last child and the run list's tail") {
    TaskFixture f;
    f.link_siblings({f.task(1), f.task(2)}, TaskFixture::address(0));
    f.task(0)->first_child = xmem::GuestPtr<Task>::from(f.task(1));
    // A scheduled task already on run list 1, so its tail is that task's run_next.
    task::schedule(&f.manager(), f.task(7));
    const game::Footprint attach = footprint_of("task::attach", TaskFixture::address(4), {TaskFixture::address(0)});
    CHECK(attach.count == 5);
    check_region(attach, 0, TaskFixture::address(4), 0x40);
    check_region(attach, 1, TaskFixture::address(0), 0x40);   // the parent
    check_region(attach, 2, TaskFixture::address(2), 0x40);   // its last child
    check_region(attach, 3, TaskFixture::kManager, kManagerBytes);
    check_region(attach, 4, addr(&f.task(7)->run_next), 4);

    // No parent and no root list: the task, the manager and the tail of run list 0 (the constructor's flags, bit 0).
    const game::Footprint construct =
        footprint_of("task::construct", TaskFixture::address(4), {0, 5, task::kFlagFirstRunList});
    CHECK(construct.count == 3);
    check_region(construct, 1, TaskFixture::kManager, kManagerBytes);
    check_region(construct, 2, addr(&f.manager().run_lists[0].first), 4);

    // No parent, but a root list: the root task in slot 0 is the parent.
    f.manager().first_root = xmem::GuestPtr<Task>::from(f.task(9));
    f.manager().tasks[0] = xmem::GuestPtr<Task>::from(f.task(0));
    const game::Footprint root = footprint_of("task::construct", TaskFixture::address(4), {0, 5, 0});
    CHECK(root.count == 5);
    check_region(root, 1, TaskFixture::address(0), 0x40);
    check_region(root, 2, TaskFixture::address(2), 0x40);
}

TEST_CASE("support footprints: kill names nothing for a killed task, and its run-list neighbours otherwise") {
    TaskFixture f;
    task::schedule(&f.manager(), f.task(1));
    task::schedule(&f.manager(), f.task(2));
    const game::Footprint first = footprint_of("task::kill", 0, {TaskFixture::address(1)});
    CHECK(first.count == 4);
    check_region(first, 0, TaskFixture::address(1), 0x40);
    check_region(first, 1, TaskFixture::kManager, kManagerBytes);
    check_region(first, 2, addr(&f.manager().run_lists[1].first), 4);   // its run_link
    check_region(first, 3, TaskFixture::address(2), 0x40);               // its run_next
    f.task(3)->flags = task::kFlagKilled;
    CHECK(footprint_of("task::kill", 0, {TaskFixture::address(3)}).count == 0);
    CHECK(footprint_of("task::kill", 0, {TaskFixture::address(4)}).count == 2);   // on no run list
}

TEST_CASE("support footprints: schedule and unschedule name the run-list dwords they rewrite") {
    TaskFixture f;
    task::schedule(&f.manager(), f.task(1));
    const game::Footprint scheduled = footprint_of("task::schedule", TaskFixture::kManager, {TaskFixture::address(2)});
    CHECK(scheduled.count == 3);
    check_region(scheduled, 0, TaskFixture::kManager, kManagerBytes);
    check_region(scheduled, 1, TaskFixture::address(2), 0x40);
    check_region(scheduled, 2, addr(&f.task(1)->run_next), 4);
    f.task(3)->flags = task::kFlagNotScheduled;
    CHECK(footprint_of("task::schedule", TaskFixture::kManager, {TaskFixture::address(3)}).count == 2);

    task::schedule(&f.manager(), f.task(2));
    const game::Footprint middle = footprint_of("task::unschedule", TaskFixture::kManager, {TaskFixture::address(1)});
    CHECK(middle.count == 2);
    check_region(middle, 0, addr(&f.manager().run_lists[1].first), 4);
    check_region(middle, 1, addr(&f.task(2)->run_link), 4);
    const game::Footprint last = footprint_of("task::unschedule", TaskFixture::kManager, {TaskFixture::address(2)});
    check_region(last, 0, addr(&f.task(1)->run_next), 4);
    check_region(last, 1, addr(&f.manager().run_lists[1].last_link), 4);
    CHECK(footprint_of("task::unschedule", TaskFixture::kManager, {TaskFixture::address(5)}).count == 0);
}

TEST_CASE("support footprints: clear_chain names each chained child's state, and overflows on a loop") {
    TaskFixture f;
    task::ChainedTask* x = f.chained(0);
    task::ChainedTask* y = f.chained(1);
    f.link_siblings({&x->task, &y->task}, TaskFixture::address(0));
    f.task(0)->first_child = xmem::GuestPtr<Task>::from(&x->task);
    x->chain_id = 1, x->next_chain_id = 2;
    y->chain_id = 2, y->next_chain_id = 3;   // 3: no such child
    const game::Footprint chain = footprint_of("task::clear_chain", TaskFixture::address(0), {1});
    CHECK(chain.count == 2);
    check_region(chain, 0, TaskFixture::chained_address(0) + 0x14CC, 4);
    check_region(chain, 1, TaskFixture::chained_address(1) + 0x14CC, 4);
    CHECK(!chain.overflowed);
    CHECK(footprint_of("task::clear_chain", TaskFixture::address(0), {7}).count == 0);
    y->next_chain_id = 1;   // a loop: the original would never return
    CHECK(footprint_of("task::clear_chain", TaskFixture::address(0), {1}).overflowed);
}

TEST_CASE("support footprints: the radix pass names the buckets and each node's link, or one span past 7 nodes") {
    TaskFixture f;
    constexpr uint32_t kSortFields = TaskFixture::kManager + 0x7FAC;
    constexpr uint32_t kSortBytes = 0x87B4 - 0x7FAC;   // sort_first, sort_last_link and both bucket arrays

    f.make_sort_list({});
    const game::Footprint empty = footprint_of("task::radix_pass_descending", TaskFixture::kManager, {0});
    CHECK(empty.count == 1);
    check_region(empty, 0, kSortFields, kSortBytes);
    CHECK(footprint_of("task::radix_pass_descending", 0, {0}).count == 0);

    // Seven nodes (one at an odd address) fit in the regions left: one each, in list order.
    std::vector<xmem::GuestAddr> nodes = {TaskFixture::node(3), TaskFixture::node(1, 1), TaskFixture::node(2),
                                          TaskFixture::node(7), TaskFixture::node(5), TaskFixture::node(4),
                                          TaskFixture::node(6)};
    f.make_sort_list(nodes);
    const game::Footprint seven = footprint_of("task::radix_pass_descending", TaskFixture::kManager, {8});
    CHECK(seven.count == 8);
    CHECK(!seven.overflowed);
    check_region(seven, 0, kSortFields, kSortBytes);
    for (uint32_t i = 0; i < 7; ++i) check_region(seven, i + 1, nodes[i] + 0x40, 4);

    // Past seven: the links in address order, cut at the six widest gaps. Two heaps of ten nodes 0x20000 bytes apart
    // (listed alternately): the gap between them is one cut, the first five 0x100-byte gaps (the lowest first among
    // equals) the others, and the rest of each heap one run, never the memory between the heaps.
    nodes.clear();
    for (uint32_t n = 0; n < 10; ++n) {
        nodes.push_back(TaskFixture::node(10 + n) + 0x20000);
        nodes.push_back(TaskFixture::node(10 + n));
    }
    f.make_sort_list(nodes);
    const game::Footprint twenty = footprint_of("task::radix_pass_descending", TaskFixture::kManager, {8});
    CHECK(twenty.count == 8);
    CHECK(!twenty.overflowed);
    check_region(twenty, 0, kSortFields, kSortBytes);
    for (uint32_t n = 0; n < 5; ++n) check_region(twenty, 1 + n, TaskFixture::node(10 + n) + 0x40, 4);
    check_region(twenty, 6, TaskFixture::node(15) + 0x40, 4 * 0x100 + 4);   // nodes 15 to 19
    check_region(twenty, 7, TaskFixture::node(10) + 0x20040, 9 * 0x100 + 4);   // the other heap's ten
}

TEST_CASE("support footprints: the sort list's clear, head, append and sort (plan M18 T6.5)") {
    TaskFixture f;
    constexpr uint32_t kSortFields = TaskFixture::kManager + 0x7FAC;
    // 0x000129D0 writes sort_first and sort_last_link; 0x000129F0 writes nothing.
    const game::Footprint cleared = footprint_of("task::clear_sort_list", TaskFixture::kManager, {});
    CHECK(cleared.count == 1);
    check_region(cleared, 0, kSortFields, 8);
    CHECK(footprint_of("task::first_sorted", TaskFixture::kManager, {}).count == 0);

    // 0x00012A00 on an empty list: the node's link, the last link, and the dword it names (sort_first).
    f.make_sort_list({});
    const xmem::GuestAddr node = TaskFixture::node(2, 1);
    const game::Footprint first = footprint_of("task::append_sorted", TaskFixture::kManager, {node});
    CHECK(first.count == 3);
    check_region(first, 0, node + 0x40, 4);
    check_region(first, 1, kSortFields + 4, 4);
    check_region(first, 2, kSortFields, 4);
    // After a node: the dword the last link names is that node's link.
    f.make_sort_list({TaskFixture::node(5)});
    const game::Footprint second = footprint_of("task::append_sorted", TaskFixture::kManager, {node});
    CHECK(second.count == 3);
    check_region(second, 2, TaskFixture::node(5) + 0x40, 4);
    CHECK(footprint_of("task::append_sorted", 0, {node}).count == 0);

    // 0x000131A0 moves the same nodes as each of its four passes: the radix pass's footprint.
    f.make_sort_list({TaskFixture::node(3), TaskFixture::node(1, 1)});
    const game::Footprint sorted = footprint_of("task::sort_descending", TaskFixture::kManager, {});
    CHECK(sorted.count == 3);
    check_region(sorted, 0, kSortFields, 0x87B4 - 0x7FAC);
    check_region(sorted, 1, TaskFixture::node(3) + 0x40, 4);
    check_region(sorted, 2, TaskFixture::node(1, 1) + 0x40, 4);
}

TEST_CASE("support footprints: the task manager's table and values, by template") {
    TaskFixture f;
    for (const char* name : {"task::set_value", "task::register_task", "task::unregister_task"}) {
        CAPTURE(name);
        const game::Footprint fp = footprint_of(name, TaskFixture::kManager, {1, 2});
        CHECK(fp.count == 1);
        check_region(fp, 0, TaskFixture::kManager, kManagerBytes);
    }
    CHECK(footprint_of("task::find_task", TaskFixture::kManager, {1}).count == 0);
}

TEST_CASE("support footprints: the collision world, the drawing objects, frames, the generator and digits") {
    TaskFixture f;   // guest memory from 0x0022F000: the world at 0x0022FCE8 is in it
    namespace c = game::collision;
    f.at<c::World>(c::kWorld).first_list_last_link = 0x00238020;
    const game::Footprint entry = footprint_of("collision::add_entry", c::kWorld, {0x00239000});
    CHECK(entry.count == 3);
    check_region(entry, 0, c::kWorld, 0x10AC);
    check_region(entry, 1, 0x00239000, 0x24);
    check_region(entry, 2, 0x00238020, 4);

    // The other six appends (spec M25-D2): each list's own last link, and the bytes of the item each writes.
    c::World& world = f.at<c::World>(c::kWorld);
    world.node_list_last_links[0] = 0x00238100;
    world.node_list_last_links[2] = 0x00238108;
    world.node_list_last_links[3] = 0x0023810C;
    world.third_list_last_link = 0x00238128;
    const game::Footprint node = footprint_of("collision::add_node_to_list_0", c::kWorld, {0x00239000});
    CHECK(node.count == 3);
    check_region(node, 1, 0x00239004, 4);
    check_region(node, 2, 0x00238100, 4);
    check_region(footprint_of("collision::add_node_to_list_2", c::kWorld, {0x00239000}), 2, 0x00238108, 4);
    const game::Footprint record = footprint_of("collision::add_record_to_list_3", c::kWorld, {0x00239000, 7});
    check_region(record, 1, 0x00239004, 0x40);
    check_region(record, 2, 0x0023810C, 4);
    const game::Footprint sixth = footprint_of("collision::add_entry_to_list_6", c::kWorld, {0x00239000});
    check_region(sixth, 1, 0x00239000, 0x24);
    check_region(sixth, 2, 0x00238128, 4);

    check_region(footprint_of("draw::construct_draw_object", 0x00239000, {}), 0, 0x00239000, 0x74);
    check_region(footprint_of("draw::transform_volume", 0, {0x00239000, 0x0023A000}), 0, 0x00239000, 0x90);
    check_region(footprint_of("motion::advance_frame", 0, {0x00239000, 0x0023A000, 0, 0}), 0, 0x0023A000, 4);
    check_region(footprint_of("random::next_fraction", 0x00251F28, {}), 0, 0x00251F28, 4);
    check_region(footprint_of("digits::write_digits", 0, {123, 3, 0x00239000, 0}), 0, 0x00239000, 12);
    CHECK(footprint_of("digits::write_digits", 0, {123, 0, 0x00239000, 0}).count == 0);
}

TEST_CASE("support footprints: the collision tree's box helpers, point-set move and walk") {
    test_support::MatrixFixture f;   // the matrix stack: the current matrix at kFirst, its cell at kCell
    namespace c = game::collision;
    using test_support::MatrixFixture;
    for (const char* name : {"collision::box_of_points", "collision::box_of_two_points", "collision::box_of_three_points"})
        check_region(footprint_of(name, 0, {0x00239000, 0x0023A000, 3, 0}), 0, 0x00239000, 24);
    CHECK(footprint_of("collision::box_of_points", 0, {0, 0x0023A000, 3}).count == 0);

    // A point set at kSpare with 3 points: its box and index, and the buffer the flipped index selects.
    constexpr xmem::GuestAddr kSet = MatrixFixture::kSpare, kBuffer0 = kSet + 0x100, kBuffer1 = kSet + 0x200;
    c::PointSet& set = f.at<c::PointSet>(kSet);
    set.buffer_index = 0;
    set.buffers[0] = xmem::GuestPtr<game::Vector3>::at(kBuffer0);
    set.buffers[1] = xmem::GuestPtr<game::Vector3>::at(kBuffer1);
    set.count = 3;
    game::Footprint moved = footprint_of("collision::move_point_set", 0, {kSet});
    CHECK(moved.count == 2);
    check_region(moved, 0, kSet, 0x1C);
    check_region(moved, 1, kBuffer1, 36);   // (0 - 1) & 1 = 1
    set.buffer_index = 1;
    check_region(footprint_of("collision::move_point_set", 0, {kSet}), 1, kBuffer0, 36);
    CHECK(footprint_of("collision::move_point_set", 0, {0}).count == 0);

    // Two nodes, a root and its child, sharing the set: two pushes deep, the cell, then the set and both buffers.
    constexpr xmem::GuestAddr kRoot = MatrixFixture::kSpare + 0x400, kChild = kRoot + 0x40, kTree = kRoot + 0x80;
    c::TreeNode& root = f.at<c::TreeNode>(kRoot);
    c::TreeNode& child = f.at<c::TreeNode>(kChild);
    root.points = xmem::GuestPtr<c::PointSet>::at(kSet);
    root.first_child = xmem::GuestPtr<c::TreeNode>::at(kChild);
    child.points = xmem::GuestPtr<c::PointSet>::at(kSet);
    const game::Footprint tree = footprint_of("collision::move_tree", 0x0022FCE8, {kRoot});
    CHECK(tree.count == 8);
    check_region(tree, 0, MatrixFixture::kFirst + 64, 2 * 64);
    check_region(tree, 1, MatrixFixture::kCell, 4);
    check_region(tree, 2, kSet, 0x1C);
    check_region(tree, 3, kBuffer0, 36);
    check_region(tree, 4, kBuffer1, 36);
    check_region(tree, 5, kSet, 0x1C);   // the child's visit of the shared set
    f.at<c::Tree>(kTree).root = xmem::GuestPtr<c::TreeNode>::at(kRoot);
    const game::Footprint at = footprint_of("collision::move_tree_at", 0x0022FCE8, {kTree});
    CHECK(at.count == tree.count);
    CHECK(footprint_of("collision::move_tree", 0x0022FCE8, {0}).count == 0);

    // More sets than regions: one run past the cell (the nodes' sets lie close together here).
    constexpr xmem::GuestAddr kNodes = MatrixFixture::kSpare + 0x800, kSets = MatrixFixture::kSpare + 0x1000;
    for (uint32_t i = 0; i < 4; ++i) {
        c::TreeNode& n = f.at<c::TreeNode>(kNodes + 0x40 * i);
        n.points = xmem::GuestPtr<c::PointSet>::at(kSets + 0x40 * i);
        n.next_sibling = i < 3 ? xmem::GuestPtr<c::TreeNode>::at(kNodes + 0x40 * (i + 1)) : xmem::GuestPtr<c::TreeNode>();
        f.at<c::PointSet>(kSets + 0x40 * i).count = 0;
    }
    const game::Footprint siblings = footprint_of("collision::move_tree", 0x0022FCE8, {kNodes});
    REQUIRE(siblings.count == 6);   // 4 sets fit in the 6 regions left
    check_region(siblings, 0, MatrixFixture::kFirst + 64, 64);   // siblings stay one level deep
    for (uint32_t i = 0; i < 4; ++i) check_region(siblings, 2 + i, kSets + 0x40 * i, 0x1C);
    // One point in each set and two buffers each, far from the sets: 12 spans in the 6 regions left, cut at the widest
    // gaps, and every span inside a region.
    const auto covered = [](const game::Footprint& fp, uint32_t address, uint32_t size) {
        for (uint32_t r = 0; r < fp.count; ++r)
            if (address >= fp.regions[r].address && address + size <= fp.regions[r].address + fp.regions[r].size)
                return true;
        return false;
    };
    for (uint32_t i = 0; i < 4; ++i) {
        c::PointSet& s = f.at<c::PointSet>(kSets + 0x40 * i);
        s.count = 1;
        s.buffers[0] = xmem::GuestPtr<game::Vector3>::at(kSets + 0x800 + 0x20 * i);
        s.buffers[1] = xmem::GuestPtr<game::Vector3>::at(kSets + 0x810 + 0x20 * i);
    }
    const game::Footprint clustered = footprint_of("collision::move_tree", 0x0022FCE8, {kNodes});
    CHECK_FALSE(clustered.overflowed);
    CHECK(clustered.count == game::Footprint::kMaxRegions);
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(covered(clustered, kSets + 0x40 * i, 0x1C));
        CHECK(covered(clustered, kSets + 0x800 + 0x20 * i, 12));
        CHECK(covered(clustered, kSets + 0x810 + 0x20 * i, 12));
    }
    CHECK_FALSE(covered(clustered, kSets + 0x100, 0x700));   // the widest gap, between the sets and the buffers, is cut

    // A loop overflows the footprint.
    f.at<c::TreeNode>(kNodes + 0xC0).next_sibling = xmem::GuestPtr<c::TreeNode>::at(kNodes);
    CHECK(footprint_of("collision::move_tree", 0x0022FCE8, {kNodes}).overflowed);
}

TEST_CASE("support footprints: the gamma ramp's tables by channel, and the material colour's bytes by selector") {
    test_support::GuestMemory f(0x00239000, 0x0023B000);
    constexpr uint32_t kObject = 0x00239000;
    check_region(footprint_of("draw::build_gamma_ramp", 0, {kObject, 0, 0, 1}), 0, kObject + 0x004, 256);
    check_region(footprint_of("draw::build_gamma_ramp", 0, {kObject, 0, 0, 2}), 0, kObject + 0x104, 256);
    check_region(footprint_of("draw::build_gamma_ramp", 0, {kObject, 0, 0, 3}), 0, kObject + 0x204, 256);
    check_region(footprint_of("draw::build_gamma_ramp", 0, {kObject, 0, 0, 4}), 0, kObject + 0x004, 0x300);
    CHECK(footprint_of("draw::build_gamma_ramp", 0, {kObject, 0, 0, 5}).count == 0);
    CHECK(footprint_of("draw::pack_rgb", 0, {kObject}).count == 0);
    CHECK(footprint_of("draw::pack_argb", 0, {kObject}).count == 0);
    constexpr uint32_t kOut = 0x0023A000;
    for (uint32_t selector : {1u, 2u, 4u, 8u, 0x10u})
        check_region(footprint_of("draw::get_material_colour", 0, {kObject, 0, selector, kOut}), 0, kOut, 4);
    check_region(footprint_of("draw::get_material_colour", 0, {kObject, 0, 0x20, kOut}), 0, kOut, 0x14);
    check_region(footprint_of("draw::get_material_colour", 0, {kObject, 0, 0x100, kOut}), 0, kOut, 0x44);
    CHECK(footprint_of("draw::get_material_colour", 0, {kObject, 0, 3, kOut}).count == 0);
}
