// The task manager's methods and killing tasks (game/src/task/manager.cpp, kill.cpp): the run lists (0x000127F0,
// 0x00012840), the task table (0x00012870, 0x00012890, 0x000128C0), the values (0x000127C0), and kill (0x00011BE0)
// and kill_list (0x00011C20).
#include <doctest/doctest.h>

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
