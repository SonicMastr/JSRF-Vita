// The task manager's methods (task.h): its values, run lists and table of tasks, 0x000127C0-0x000128C0.
#include "game/global.h"
#include "split/split.h"
#include "task/task.h"

namespace game::task {
namespace {

using xmem::GuestAddr;
using xmem::GuestPtr;

// The dword `index` dwords after the manager's field at `offset`, as the original addresses it
// ([ECX + index*4 + offset]): with no bounds, and wrapping in 32 bits, so a negative index reads before the field.
GuestAddr& dword_at(const TaskManager* self, uint32_t offset, int32_t index) {
    return global<GuestAddr>(xmem::guest(self) + offset + uint32_t(index) * 4);
}

constexpr uint32_t kTasksOffset = 0x98;
constexpr uint32_t kValuesOffset = 0x7868;

RunListHook g_run_list_hook = nullptr;

}  // namespace

void set_run_list_hook(RunListHook hook) {
    g_run_list_hook = hook;
}

// MOV [ECX + EDX*4 + 0x7868],EAX with EAX = value, which stays in EAX.
uint32_t set_value(TaskManager* self, int32_t index, uint32_t value) {
    split::refuse_on_worker("task::set_value (0x000127C0)");   // the task manager and the tree are shared (spec M25-D3)
    dword_at(self, kValuesOffset, index) = value;
    return value;
}

// TAILQ_INSERT_TAIL. The flags are read once (EDX). An unscheduled task gets its three links cleared. Otherwise, with
// ECX the list's last_link field: task->run_link = *ECX; **ECX = task (ECX read again); *ECX = &task->run_next;
// task->run_next = 0; task->run_list_last = ECX.
void schedule(TaskManager* self, Task* task) {
    split::refuse_on_worker("task::schedule (0x000127F0)");   // the task manager and the tree are shared (spec M25-D3)
    if (g_run_list_hook) g_run_list_hook();   // spec M19-D4
    const uint32_t flags = task->flags;
    if ((flags & kFlagNotScheduled) != 0) {
        task->run_next = GuestPtr<Task>();
        task->run_link = 0;
        task->run_list_last = 0;
        return;
    }
    RunList& list = self->run_lists[(flags & kFlagFirstRunList) != 0 ? 0 : 1];
    task->run_link = list.last_link;
    global<GuestAddr>(list.last_link) = xmem::guest(task);
    list.last_link = xmem::guest(&task->run_next);
    task->run_next = GuestPtr<Task>();
    task->run_list_last = xmem::guest(&list.last_link);
}

// TAILQ_REMOVE, for a task whose run_list_last is set: *run_link = run_next; then the next task's run_link, or (for the
// last task) the list's last_link, becomes run_link. Each field is read again after the first store, as the original
// does. ECX (the manager) is overwritten before use.
void unschedule(TaskManager* /*self*/, Task* task) {
    split::refuse_on_worker("task::unschedule (0x00012840)");   // the task manager and the tree are shared (spec M25-D3)
    if (g_run_list_hook) g_run_list_hook();   // spec M19-D4
    if (task->run_list_last == 0) return;
    global<GuestAddr>(task->run_link) = task->run_next.address();
    if (task->run_next) {
        task->run_next->run_link = task->run_link;
        return;
    }
    global<GuestAddr>(task->run_list_last) = task->run_link;
}

// TEST EAX,EAX; JL; CMP EAX,0x1DF4; JGE: signed bounds.
void register_task(TaskManager* self, int32_t id, Task* task) {
    split::refuse_on_worker("task::register_task (0x00012870)");   // the task manager and the tree are shared (spec M25-D3)
    if (id < 0 || id >= int32_t(kTaskSlots)) return;
    self->tasks[id] = GuestPtr<Task>::from(task);
}

// JL only: no upper bound. The slot is cleared only when it is set (the store is skipped for 0, to the same effect).
void unregister_task(TaskManager* self, int32_t id) {
    split::refuse_on_worker("task::unregister_task (0x00012890)");   // the task manager and the tree are shared (spec M25-D3)
    if (id < 0) return;
    GuestAddr& slot = dword_at(self, kTasksOffset, id);
    if (slot != 0) slot = 0;
}

// JL to XOR EAX,EAX; otherwise MOV EAX,[ECX + EAX*4 + 0x98] with no upper bound.
Task* find_task(TaskManager* self, int32_t id) {
    if (id < 0) return nullptr;
    return GuestPtr<Task>::at(dword_at(self, kTasksOffset, id)).get();
}

xmem::GuestAddr find_in_game(int32_t id) {
    if (id < 0) return 0;
    return dword_at(&manager(), kTasksOffset, id);
}

}  // namespace game::task
