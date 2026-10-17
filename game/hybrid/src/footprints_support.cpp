#include "footprints_support.h"

#include <cstddef>
#include <cstring>

#include "collision/collision.h"
#include "footprints.h"
#include "game/global.h"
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

void collision_entry_added(const FootprintCall& call, Footprint& out) {
    out.add(call.ecx, sizeof(collision::World));
    if (call.stack_count < 1) return;
    out.add(call.stack[0], sizeof(collision::Entry));
    out.add(xmem::host<collision::World>(call.ecx)->first_list_last_link, 4);
}

void digits_written(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 3 || call.stack[1] == 0) return;   // a count of 0 stops the program (game::unreachable)
    out.add(call.stack[2], call.stack[1] * 4);
}

}  // namespace game::footprints
