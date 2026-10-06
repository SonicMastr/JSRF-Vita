// The task's constructor, destructor and place in the tree (game/src/task/task.cpp): 0x00012100, 0x00011000,
// 0x00011B60 and 0x00012020, on a manager and tasks in guest memory. Fields the code must write start as 0xAA bytes,
// so a missed store shows.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "kernel_fake.h"
#include "task_fixture.h"

namespace task = game::task;
using task::Task;
using test_support::TaskFixture;

namespace {

constexpr uint32_t kGarbage = 0xAAAAAAAA;
constexpr xmem::GuestAddr kDerivedVtable = 0x001C9990;   // some derived class's vtable

void fill_garbage(Task* t) {
    std::memset(xmem::host<uint8_t>(xmem::guest(t)), 0xAA, sizeof(Task));   // as bytes: Task has GuestPtr members
}

xmem::GuestAddr addr(const void* p) {
    return xmem::guest(p);
}

}  // namespace

TEST_CASE("task: construct under a childless parent registers, links, schedules on run list 0 and counts it") {
    TaskFixture f;
    Task* parent = f.task(0);
    Task* t = f.task(1);
    fill_garbage(t);
    f.manager().task_count = 5;

    Task* result = task::construct(t, parent, 0x123, 0x00000011);   // bit 0: run list 0

    CHECK(result == t);
    CHECK(t->vtable == task::kTaskVtable);
    CHECK(t->id == 0x123);
    CHECK(t->flags == 0x00000011u);
    CHECK(t->value_0x0C == 1u);
    CHECK(t->value_0x14 == 0u);
    CHECK(t->parent.address() == TaskFixture::address(0));
    CHECK(t->first_child.address() == 0u);
    CHECK(t->previous.address() == 0u);
    CHECK(t->next.address() == 0u);
    CHECK(parent->first_child.address() == TaskFixture::address(1));
    CHECK(f.manager().tasks[0x123].address() == TaskFixture::address(1));
    CHECK(f.manager().task_count == 6u);
    // Run list 0: the task is first and last; its link is the list's `first`, its list the head's last_link.
    CHECK(f.run_list(0) == std::vector<xmem::GuestAddr>{TaskFixture::address(1)});
    CHECK(f.run_list(1).empty());
    CHECK(t->run_next.address() == 0u);
    CHECK(t->run_link == addr(&f.manager().run_lists[0].first));
    CHECK(t->run_list_last == addr(&f.manager().run_lists[0].last_link));
    CHECK(f.manager().run_lists[0].last_link == addr(&t->run_next));
    // The untouched fields keep their bytes.
    CHECK(f.dword(TaskFixture::address(1) + 0x10) == kGarbage);
    CHECK(f.dword(TaskFixture::address(1) + 0x18) == kGarbage);
}

TEST_CASE("task: construct after existing children appends the task as the last sibling") {
    TaskFixture f;
    Task* parent = f.task(0);
    Task* a = f.task(1);
    Task* b = f.task(2);
    f.link_siblings({a, b}, TaskFixture::address(0));
    parent->first_child = xmem::GuestPtr<Task>::from(a);
    Task* t = f.task(3);
    fill_garbage(t);

    task::construct(t, parent, 7, 0);

    CHECK(parent->first_child.address() == TaskFixture::address(1));
    CHECK(b->next.address() == TaskFixture::address(3));
    CHECK(t->previous.address() == TaskFixture::address(2));
    CHECK(t->next.address() == 0u);
    CHECK(t->parent.address() == TaskFixture::address(0));
    CHECK(a->next.address() == TaskFixture::address(2));   // the earlier links stay
    CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(3)});   // bit 0 clear: run list 1
}

TEST_CASE("task: a parent with bit 30 or bit 0 set makes the child unscheduled; other bits do not") {
    for (uint32_t parent_flags : {0x40000000u, 0x00000001u, 0x40000001u, 0x00000002u, 0x80000000u}) {
        CAPTURE(parent_flags);
        TaskFixture f;
        Task* parent = f.task(0);
        parent->flags = parent_flags;
        Task* t = f.task(1);
        fill_garbage(t);
        task::construct(t, parent, 1, 0x00000100);
        const bool inherits = (parent_flags & 0x40000001u) != 0;
        CHECK(t->flags == (inherits ? 0x40000100u : 0x00000100u));
        if (inherits) {
            CHECK(t->run_next.address() == 0u);
            CHECK(t->run_link == 0u);
            CHECK(t->run_list_last == 0u);
            CHECK(f.run_list(1).empty());
        } else {
            CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(1)});
        }
    }
}

TEST_CASE("task: construct registers only ids from 0 to 0x1DF3") {
    TaskFixture f;
    Task* parent = f.task(0);
    task::construct(f.task(1), parent, 0x1DF3, 0);
    CHECK(f.manager().tasks[0x1DF3].address() == TaskFixture::address(1));
    task::construct(f.task(2), parent, 0, 0);
    CHECK(f.manager().tasks[0].address() == TaskFixture::address(2));
    // 0x1DF4 would be values[0], and -1 the dword before the table: neither is written.
    task::construct(f.task(3), parent, 0x1DF4, 0);
    CHECK(f.manager().values[0] == 0u);
    task::construct(f.task(4), parent, -1, 0);
    CHECK(f.dword(TaskFixture::kManager + 0x94) == 0u);
    CHECK(f.manager().task_count == 4u);
}

TEST_CASE("task: attach without a parent starts the root list, or joins the root task's children") {
    SUBCASE("no root list: the task becomes the first root, with no parent") {
        TaskFixture f;
        Task* t = f.task(1);
        fill_garbage(t);
        t->flags = 0x00000001;
        task::attach(t, nullptr);
        CHECK(f.manager().first_root.address() == TaskFixture::address(1));
        CHECK(t->parent.address() == 0u);
        CHECK(f.run_list(0) == std::vector<xmem::GuestAddr>{TaskFixture::address(1)});
    }
    SUBCASE("a root list, and a root task (slot 0) without children: the task is its first child") {
        TaskFixture f;
        Task* root = f.task(0);
        f.manager().first_root = xmem::GuestPtr<Task>::from(root);
        f.manager().tasks[0] = xmem::GuestPtr<Task>::from(root);
        root->flags = 0x40000001;   // not inherited without an explicit parent
        Task* t = f.task(1);
        t->flags = 0;
        task::attach(t, nullptr);
        CHECK(root->first_child.address() == TaskFixture::address(1));
        CHECK(t->parent.address() == TaskFixture::address(0));
        CHECK(t->flags == 0u);
        CHECK(f.run_list(1) == std::vector<xmem::GuestAddr>{TaskFixture::address(1)});
    }
    SUBCASE("a root task with children: the task is appended after the last") {
        TaskFixture f;
        Task* root = f.task(0);
        f.manager().first_root = xmem::GuestPtr<Task>::at(TaskFixture::address(9));   // any task: only tested for 0
        f.manager().tasks[0] = xmem::GuestPtr<Task>::from(root);
        Task* a = f.task(1);
        Task* b = f.task(2);
        Task* c = f.task(3);
        f.link_siblings({a, b, c}, TaskFixture::address(0));
        root->first_child = xmem::GuestPtr<Task>::from(a);
        Task* t = f.task(4);
        task::attach(t, nullptr);
        CHECK(c->next.address() == TaskFixture::address(4));
        CHECK(t->previous.address() == TaskFixture::address(3));
        CHECK(t->parent.address() == TaskFixture::address(0));
        CHECK(root->first_child.address() == TaskFixture::address(1));
        CHECK(f.manager().first_root.address() == TaskFixture::address(9));
    }
}

TEST_CASE("task: attach without a parent stops when root tasks exist but slot 0 is empty") {
    TaskFixture f;
    test_support::FakeKernel kernel(f, 0x002B0000, 0x002C0000);
    f.manager().first_root = xmem::GuestPtr<Task>::at(TaskFixture::address(0));
    const std::string message = test_support::stop_message([&] { task::attach(f.task(1), nullptr); });
    CHECK(message.find("unreachable") != std::string::npos);
    CHECK(message.find("0x00012020") != std::string::npos);
}

TEST_CASE("task: append_sibling walks to the last sibling and links the task after it") {
    TaskFixture f;
    Task* a = f.task(1);
    Task* b = f.task(2);
    f.link_siblings({a, b}, TaskFixture::address(0));
    Task* t = f.task(3);
    fill_garbage(t);
    task::append_sibling(t, a, f.task(5));
    CHECK(b->next.address() == TaskFixture::address(3));
    CHECK(t->previous.address() == TaskFixture::address(2));
    CHECK(t->parent.address() == TaskFixture::address(5));
    CHECK(t->next.address() == kGarbage);   // not written: the caller cleared it
    // A list of one.
    Task* u = f.task(4);
    task::append_sibling(u, f.task(6), f.task(0));
    CHECK(f.task(6)->next.address() == TaskFixture::address(4));
    CHECK(u->previous.address() == TaskFixture::address(6));
}

TEST_CASE("task: destroy unlinks a middle sibling, resets the vtable and uncounts it") {
    TaskFixture f;
    Task* a = f.task(1);
    Task* b = f.task(2);
    Task* c = f.task(3);
    f.link_siblings({a, b, c}, TaskFixture::address(0));
    f.task(0)->first_child = xmem::GuestPtr<Task>::from(a);
    b->vtable = kDerivedVtable;
    f.manager().task_count = 3;
    CHECK(task::destroy(b) == TaskFixture::kManager);
    CHECK(b->vtable == task::kTaskVtable);
    CHECK(a->next.address() == TaskFixture::address(3));
    CHECK(c->previous.address() == TaskFixture::address(1));
    CHECK(f.manager().task_count == 2u);
    CHECK(f.task(0)->first_child.address() == TaskFixture::address(1));
    // Its own links are left as they were.
    CHECK(b->previous.address() == TaskFixture::address(1));
    CHECK(b->next.address() == TaskFixture::address(3));
}

TEST_CASE("task: destroy of the last sibling ends the list at the previous one") {
    TaskFixture f;
    Task* a = f.task(1);
    Task* b = f.task(2);
    f.link_siblings({a, b}, TaskFixture::address(0));
    task::destroy(b);
    CHECK(a->next.address() == 0u);
    CHECK(f.manager().task_count == 0xFFFFFFFFu);   // DEC wraps
}

TEST_CASE("task: destroy of a first child moves the parent's first child on, or clears it") {
    TaskFixture f;
    Task* parent = f.task(0);
    Task* a = f.task(1);
    Task* b = f.task(2);
    f.link_siblings({a, b}, TaskFixture::address(0));
    parent->first_child = xmem::GuestPtr<Task>::from(a);
    task::destroy(a);
    CHECK(parent->first_child.address() == TaskFixture::address(2));
    CHECK(b->previous.address() == 0u);
    task::destroy(b);   // now the only child: no next to unlink
    CHECK(parent->first_child.address() == 0u);
    CHECK(f.manager().first_root.address() == 0u);
}

TEST_CASE("task: destroy of the first root task moves the manager's root list on") {
    TaskFixture f;
    Task* a = f.task(1);
    Task* b = f.task(2);
    f.link_siblings({a, b}, 0);
    f.manager().first_root = xmem::GuestPtr<Task>::from(a);
    task::destroy(a);
    CHECK(f.manager().first_root.address() == TaskFixture::address(2));
    CHECK(b->previous.address() == 0u);
}

TEST_CASE("task: clear_chain clears each child along the chain of ids") {
    TaskFixture f;
    Task* parent = f.task(0);
    task::ChainedTask* x = f.chained(0);
    task::ChainedTask* y = f.chained(1);
    task::ChainedTask* z = f.chained(2);
    task::ChainedTask* w = f.chained(3);
    f.link_siblings({&x->task, &y->task, &z->task, &w->task}, TaskFixture::address(0));
    parent->first_child = xmem::GuestPtr<Task>::from(&x->task);
    // y (5) -> 7 -> end; z (9) -> 11, which no child has. Both x and w have id 7: the search from the first child
    // finds x, so w is never reached.
    x->chain_id = 7, x->next_chain_id = 0;
    y->chain_id = 5, y->next_chain_id = 7;
    z->chain_id = 9, z->next_chain_id = 11;
    w->chain_id = 7, w->next_chain_id = 0;
    for (task::ChainedTask* c : {x, y, z, w}) c->chain_state = 0x55;

    CHECK(task::clear_chain(parent, 5) == 0u);
    CHECK(y->chain_state == 0u);
    CHECK(x->chain_state == 0u);
    CHECK(w->chain_state == 0x55u);
    CHECK(z->chain_state == 0x55u);

    CHECK(task::clear_chain(parent, 9) == 11u);   // the missing link is returned
    CHECK(z->chain_state == 0u);
    CHECK(w->chain_state == 0x55u);

    CHECK(task::clear_chain(parent, 3) == 0u);    // no such child
    CHECK(w->chain_state == 0x55u);
    CHECK(task::clear_chain(f.task(1), 5) == 0u);   // no children at all
}
