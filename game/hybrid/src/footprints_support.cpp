#include "footprints_support.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

#include "collision/collision.h"
#include "draw/draw.h"
#include "footprints.h"
#include "game/global.h"
#include "matrix/matrix.h"
#include "task/task.h"

namespace game::footprints {
namespace {

using task::Task;
using task::TaskManager;

constexpr uint32_t kTaskBytes = sizeof(Task);
constexpr uint32_t kManagerBytes = sizeof(TaskManager);

const Task& task_at(xmem::GuestAddr address) {
    return *xmem::host<Task>(address);
}
xmem::GuestAddr manager_address() {
    return global<xmem::GuestAddr>(task::kManagerPointer);
}
// The root class's fields of the task at `address`, unless it is null.
void add_task(Footprint& out, xmem::GuestAddr address) {
    if (address != 0) out.add(address, kTaskBytes);
}
// The last sibling of the list that starts at `first` (0x00011B60's walk).
xmem::GuestAddr last_sibling(xmem::GuestAddr first) {
    xmem::GuestAddr last = first;
    while (task_at(last).next) last = task_at(last).next.address();
    return last;
}
// The dword the last_link of the run list `flags` picks points at: where schedule stores the task's address.
void add_run_list_tail(Footprint& out, uint32_t flags) {
    const TaskManager& m = *xmem::host<TaskManager>(manager_address());
    out.add(m.run_lists[(flags & task::kFlagFirstRunList) != 0 ? 0 : 1].last_link, 4);
}
// The task at ECX attached under `parent` with `flags` (0x00012020's paths, read before it runs).
void attached(const FootprintCall& call, xmem::GuestAddr parent, uint32_t flags, Footprint& out) {
    add_task(out, call.ecx);
    if (parent == 0) {
        const TaskManager& m = *xmem::host<TaskManager>(manager_address());
        if (m.first_root) parent = m.tasks[0].address();   // the root task; first_root and slot 0 are in the manager
    }
    add_task(out, parent);
    if (parent != 0 && task_at(parent).first_child) add_task(out, last_sibling(task_at(parent).first_child.address()));
    out.add(manager_address(), kManagerBytes);
    add_run_list_tail(out, flags);
}

}  // namespace

void task_destroyed(const FootprintCall& call, Footprint& out) {
    const Task& t = task_at(call.ecx);
    out.add(call.ecx, kTaskBytes);
    add_task(out, t.next.address());
    add_task(out, t.previous.address());
    add_task(out, t.parent.address());
    out.add(manager_address(), kManagerBytes);
}

void sibling_appended(const FootprintCall& call, Footprint& out) {
    out.add(call.ecx, kTaskBytes);
    if (call.stack_count >= 1 && call.stack[0] != 0) out.add(last_sibling(call.stack[0]), kTaskBytes);
}

void task_attached(const FootprintCall& call, Footprint& out) {
    attached(call, call.stack_count >= 1 ? call.stack[0] : 0, task_at(call.ecx).flags, out);
}

void task_constructed(const FootprintCall& call, Footprint& out) {
    attached(call, call.stack_count >= 1 ? call.stack[0] : 0, call.stack_count >= 3 ? call.stack[2] : 0, out);
}

void task_killed(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    const Task& t = task_at(call.stack[0]);
    if ((t.flags & task::kFlagKilled) != 0) return;
    out.add(call.stack[0], kTaskBytes);
    out.add(manager_address(), kManagerBytes);
    if (t.run_list_last != 0) {
        out.add(t.run_link, 4);
        add_task(out, t.run_next.address());
    }
}

void task_scheduled(const FootprintCall& call, Footprint& out) {
    out.add(call.ecx, kManagerBytes);
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    out.add(call.stack[0], kTaskBytes);
    const uint32_t flags = task_at(call.stack[0]).flags;
    if ((flags & task::kFlagNotScheduled) == 0) {
        const TaskManager& m = *xmem::host<TaskManager>(call.ecx);
        out.add(m.run_lists[(flags & task::kFlagFirstRunList) != 0 ? 0 : 1].last_link, 4);
    }
}

void task_unscheduled(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    const Task& t = task_at(call.stack[0]);
    if (t.run_list_last == 0) return;
    out.add(t.run_link, 4);
    if (t.run_next) out.add(t.run_next.address() + uint32_t(offsetof(Task, run_link)), 4);
    else out.add(t.run_list_last, 4);
}

void chain_cleared(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    // The children with chain_id `id`, from the first: what 0x000607B0's searches find.
    auto find = [&](uint32_t id) -> xmem::GuestAddr {
        for (xmem::GuestAddr c = task_at(call.ecx).first_child.address(); c != 0; c = task_at(c).next.address())
            if (xmem::host<task::ChainedTask>(c)->chain_id == id) return c;
        return 0;
    };
    uint32_t id = call.stack[0];
    // A chain that loops would make the original loop for ever; one region past the limit marks the footprint
    // overflowed, which stops the A/B run, so this walk stops there too.
    for (uint32_t steps = 0; steps <= Footprint::kMaxRegions; ++steps) {
        const xmem::GuestAddr child = find(id);
        if (child == 0) return;
        out.add(child + uint32_t(offsetof(task::ChainedTask, chain_state)), 4);
        id = xmem::host<task::ChainedTask>(child)->next_chain_id;
        if (id == 0 || find(id) == 0) return;
    }
}

void radix_pass_sorted(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    // sort_first through bucket_last_link[255]: every manager dword the pass writes, and the dwords the links in it name
    // when they point back into the manager (&sort_first, &bucket_first[b]).
    constexpr uint32_t kFirst = uint32_t(offsetof(TaskManager, sort_first));
    constexpr uint32_t kEnd = uint32_t(offsetof(TaskManager, unknown_0x87B4));
    out.add(call.ecx + kFirst, kEnd - kFirst);
    // Every other dword it writes is a node's sort_next: each node's own (cleared), and the ones the bucket and sort-list
    // last links name, which are nodes' too. A list longer than kMaxNodes (or one that loops, which the original
    // survives by clearing each link as it goes) overflows the footprint, which stops an A/B run.
    constexpr uint32_t kMaxNodes = 0x10000;
    constexpr uint32_t kNext = uint32_t(offsetof(task::SortNode, sort_next));
    const xmem::GuestAddr first = xmem::host<TaskManager>(call.ecx)->sort_first;
    bool truncated = false;
    const auto each = [&](auto visit) {
        uint32_t steps = 0;
        for (xmem::GuestAddr n = first; n != 0;) {
            if (++steps > kMaxNodes) {
                truncated = true;
                return;
            }
            visit(n + kNext);
            std::memcpy(&n, xmem::host<uint8_t>(n + kNext), 4);   // a node may be at any address
        }
    };
    each_or_clusters(each, 4, out);
    if (truncated) out.overflowed = true;
}

void sort_node_appended(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0 || call.stack_count < 1) return;
    constexpr uint32_t kLastLink = uint32_t(offsetof(TaskManager, sort_last_link));
    out.add(call.stack[0] + uint32_t(offsetof(task::SortNode, sort_next)), 4);
    out.add(call.ecx + kLastLink, 4);
    uint32_t last_link;
    std::memcpy(&last_link, xmem::host<uint8_t>(call.ecx + kLastLink), 4);
    out.add(last_link, 4);
}

namespace {

// One append: the world, `item_bytes` of the item from `item_offset`, and the dword the list's last link (the world's
// dword at `last_link_offset`) points at.
void collision_item_added(const FootprintCall& call, Footprint& out, uint32_t last_link_offset, uint32_t item_offset,
                          uint32_t item_bytes) {
    out.add(call.ecx, sizeof(collision::World));
    if (call.stack_count < 1) return;
    out.add(call.stack[0] + item_offset, item_bytes);
    uint32_t last_link;
    std::memcpy(&last_link, xmem::host<uint8_t>(call.ecx + last_link_offset), 4);
    out.add(last_link, 4);
}

constexpr uint32_t kNodeNext = uint32_t(offsetof(collision::Node, next));
constexpr uint32_t kRecordValue = uint32_t(offsetof(collision::Record, value));
constexpr uint32_t kRecordBytes = uint32_t(sizeof(collision::Record)) - kRecordValue;   // +0x04..+0x44

}  // namespace

void collision_entry_added(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[4], 0, sizeof(collision::Entry));
}

void collision_node_added_0(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[0], kNodeNext, 4);
}

void collision_node_added_1(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[1], kNodeNext, 4);
}

void collision_node_added_2(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[2], kNodeNext, 4);
}

void collision_record_added(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[3], kRecordValue, kRecordBytes);
}

void collision_entry_added_5(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[5], 0, sizeof(collision::Entry));
}

void collision_entry_added_6(const FootprintCall& call, Footprint& out) {
    collision_item_added(call, out, collision::kListLastLinkOffsets[6], 0, sizeof(collision::Entry));
}

namespace {

// A run of guest bytes [start, end), 64-bit so a run that would wrap past 4 GB can be refused.
struct Span {
    uint64_t start = 0, end = 0;
};

// The spans in at most `regions` regions (at least 1): sorted, overlapping or touching spans joined, then cut at the
// `regions - 1` widest gaps, each run one region from its first start to its last end. The bytes between the spans of a
// run are added too, which only adds memory the call leaves alone; cutting at the widest gaps keeps out the distance
// between two heaps (clustered_regions in footprints.cpp does the same for addresses of one size).
void clustered_spans(std::vector<Span> spans, uint32_t regions, Footprint& out) {
    if (spans.empty()) return;
    std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.start < b.start; });
    std::vector<Span> joined;
    for (const Span& s : spans) {
        if (!joined.empty() && s.start <= joined.back().end) joined.back().end = std::max(joined.back().end, s.end);
        else joined.push_back(s);
    }
    std::vector<size_t> gaps(joined.size() - 1);   // gap i lies between joined[i] and joined[i + 1]
    for (size_t i = 0; i < gaps.size(); ++i) gaps[i] = i;
    std::stable_sort(gaps.begin(), gaps.end(), [&](size_t a, size_t b) {
        return joined[a + 1].start - joined[a].end > joined[b + 1].start - joined[b].end;
    });
    gaps.resize(std::min<size_t>(gaps.size(), regions - 1));
    std::sort(gaps.begin(), gaps.end());
    size_t first = 0;
    for (size_t cut : gaps) {
        out.add(uint32_t(joined[first].start), uint32_t(joined[cut].end - joined[first].start));
        first = cut + 1;
    }
    out.add(uint32_t(joined[first].start), uint32_t(joined.back().end - joined[first].start));
}

// The bytes 0x0001B3A0 writes in a set besides its points: the box and the buffer index.
constexpr uint32_t kPointSetWritten = uint32_t(offsetof(collision::PointSet, buffer_index)) + 4;

// Adds [start, start + size) to `spans`, or sets `overflowed` when it would wrap past 4 GB.
void add_span(std::vector<Span>& spans, xmem::GuestAddr start, uint64_t size, bool& overflowed) {
    if (size == 0) return;
    if (uint64_t(start) + size > (uint64_t(1) << 32)) {
        overflowed = true;
        return;
    }
    spans.push_back(Span{start, uint64_t(start) + size});
}

// What a walk from one node reaches: the deepest level it pushes, and its point sets' bytes.
struct TreeWalk {
    static constexpr uint32_t kMaxDepth = 256;
    static constexpr uint32_t kMaxNodes = 0x10000;
    std::vector<Span> spans;
    uint32_t depth = 0;
    uint32_t nodes = 0;
    bool overflowed = false;
};

// 0x0001D7B0's walk, reading the links as it does (the first child, then the next sibling) and each set's fields.
void walk_tree(xmem::GuestAddr node, uint32_t depth, TreeWalk& walk) {
    while (node != 0 && !walk.overflowed) {
        if (++walk.nodes > TreeWalk::kMaxNodes || depth >= TreeWalk::kMaxDepth) {
            walk.overflowed = true;
            return;
        }
        walk.depth = std::max(walk.depth, depth + 1);
        const collision::TreeNode& n = *xmem::host<collision::TreeNode>(node);
        const xmem::GuestAddr set = n.points.address();
        if (set != 0) {
            const collision::PointSet& s = *xmem::host<collision::PointSet>(set);
            add_span(walk.spans, set, kPointSetWritten, walk.overflowed);
            for (const xmem::GuestPtr<Vector3>& buffer : s.buffers)
                add_span(walk.spans, buffer.address(), uint64_t(s.count) * sizeof(Vector3), walk.overflowed);
        }
        walk_tree(n.first_child.address(), depth + 1, walk);
        node = n.next_sibling.address();
    }
}

// The footprint of a walk from `root`: the matrix stack's slots it pushes and the cell, then the sets' bytes.
void tree_moved(xmem::GuestAddr root, Footprint& out) {
    TreeWalk walk;
    walk_tree(root, 0, walk);
    if (walk.overflowed) {
        out.overflowed = true;
        return;
    }
    if (walk.depth > 0) {
        const xmem::GuestAddr cell = global<xmem::GuestAddr>(matrix::kCurrentCellPointer);
        const xmem::GuestAddr current = global<xmem::GuestAddr>(cell);
        out.add(current + uint32_t(sizeof(matrix::Matrix)), walk.depth * uint32_t(sizeof(matrix::Matrix)));
        out.add(cell, 4);
    }
    const uint32_t left = Footprint::kMaxRegions - out.count;
    if (walk.spans.size() <= left) {
        for (const Span& s : walk.spans) out.add(uint32_t(s.start), uint32_t(s.end - s.start));
    } else {
        clustered_spans(std::move(walk.spans), left == 0 ? 1 : left, out);
    }
}

}  // namespace

void collision_point_set_moved(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    const xmem::GuestAddr set = call.stack[0];
    const collision::PointSet& s = *xmem::host<collision::PointSet>(set);
    out.add(set, kPointSetWritten);
    // The buffer the flipped index selects (0x0001B3AC-0x0001B3B3, then MOV ECX,[ESI+ECX*4+0x20]).
    const uint32_t index = (s.buffer_index - 1) & 1;
    std::vector<Span> spans;
    bool overflowed = false;
    add_span(spans, s.buffers[index].address(), uint64_t(s.count) * sizeof(Vector3), overflowed);
    if (overflowed) out.overflowed = true;
    for (const Span& span : spans) out.add(uint32_t(span.start), uint32_t(span.end - span.start));
}

void collision_tree_moved(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    tree_moved(call.stack[0], out);
}

void collision_tree_at_moved(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;   // the original would fault reading the root
    tree_moved(xmem::host<collision::Tree>(call.stack[0])->root.address(), out);
}

void keyframe_cursor_of_owner(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    const xmem::GuestAddr cursor = global<xmem::GuestAddr>(call.stack[0] + 0x44);
    if (cursor != 0) out.add(cursor + 0x10, 8);
}

void gamma_tables_written(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 4 || call.stack[0] == 0) return;
    const xmem::GuestAddr ramp = call.stack[0] + uint32_t(offsetof(draw::GammaControl, ramp));
    switch (call.stack[3]) {
    case draw::kGammaRed: out.add(ramp + uint32_t(offsetof(draw::GammaRamp, red)), 256); break;
    case draw::kGammaGreen: out.add(ramp + uint32_t(offsetof(draw::GammaRamp, green)), 256); break;
    case draw::kGammaBlue: out.add(ramp + uint32_t(offsetof(draw::GammaRamp, blue)), 256); break;
    case draw::kGammaAll: out.add(ramp, sizeof(draw::GammaRamp)); break;
    default: break;
    }
}

void material_colour_written(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 4 || call.stack[3] == 0) return;
    switch (call.stack[2]) {
    case 1: case 2: case 4: case 8: case 0x10: out.add(call.stack[3], 4); break;
    case 0x20: out.add(call.stack[3], sizeof(draw::PackedMaterial)); break;
    case 0x100: out.add(call.stack[3], uint32_t(offsetof(draw::MaterialRecord, unknown_0x44))); break;
    default: break;
    }
}

void digits_written(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 3 || call.stack[1] == 0) return;   // a count of 0 stops the program (game::unreachable)
    out.add(call.stack[2], call.stack[1] * 4);
}

}  // namespace game::footprints
