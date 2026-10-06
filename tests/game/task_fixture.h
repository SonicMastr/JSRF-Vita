#pragma once
// Guest memory for the task system's tests: the manager pointer (0x0022FCE0) aiming at a zeroed manager laid out as
// 0x00012210 leaves one (both run lists empty: last_link = &first), and room for tasks, each 0x100 bytes apart (the
// root class is 0x40), and for chained tasks (0x14D0 bytes) further on.
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "guest_memory.h"
#include "task/task.h"

namespace test_support {

class TaskFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kManager = 0x00280000;
    static constexpr xmem::GuestAddr kTasks = 0x00290000;
    static constexpr xmem::GuestAddr kChained = 0x002A0000;

    TaskFixture() : GuestMemory(0x0022F000, 0x002C0000) {
        at<uint32_t>(game::task::kManagerPointer) = kManager;
        for (game::task::RunList& list : manager().run_lists) list.last_link = xmem::guest(&list.first);
    }

    game::task::TaskManager& manager() { return at<game::task::TaskManager>(kManager); }
    // Task `n` (a guest address and a host pointer).
    static xmem::GuestAddr address(uint32_t n) { return kTasks + n * 0x100; }
    game::task::Task* task(uint32_t n) { return &at<game::task::Task>(address(n)); }
    static xmem::GuestAddr chained_address(uint32_t n) { return kChained + n * 0x2000; }
    game::task::ChainedTask* chained(uint32_t n) { return &at<game::task::ChainedTask>(chained_address(n)); }

    // Links `tasks` as siblings in this order (previous and next), under `parent` (0: none).
    void link_siblings(std::initializer_list<game::task::Task*> tasks, xmem::GuestAddr parent) {
        game::task::Task* previous = nullptr;
        for (game::task::Task* t : tasks) {
            t->parent = xmem::GuestPtr<game::task::Task>::at(parent);
            t->previous = xmem::GuestPtr<game::task::Task>::from(previous);
            if (previous) previous->next = xmem::GuestPtr<game::task::Task>::from(t);
            previous = t;
        }
    }
    // The run list's tasks from first to last, following run_next.
    std::vector<xmem::GuestAddr> run_list(uint32_t index) {
        std::vector<xmem::GuestAddr> out;
        for (game::task::Task* t = manager().run_lists[index].first.get(); t; t = t->run_next.get())
            out.push_back(xmem::guest(t));
        return out;
    }
};

}  // namespace test_support
