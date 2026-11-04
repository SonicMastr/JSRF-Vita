// Killing tasks (task.h): 0x00011BE0 and 0x00011C20. A killed task keeps its place in the tree; its destructor takes
// it out later.
#include "split/split.h"
#include "task/task.h"

namespace game::task {

// MOV EAX,[ESI+4]; TEST EAX,EAX; JS: a task with bit 31 set is left alone. Otherwise OR EAX,0x80000000 is stored, then
// 0x00012840 (unschedule) and a tail jump to 0x00012890 (unregister_task) with the task's id, read after unschedule,
// both on the manager.
void kill(Task* task) {
    split::refuse_on_worker("task::kill (0x00011BE0)");   // the task manager and the tree are shared (spec M25-D3)
    if ((task->flags & kFlagKilled) != 0) return;
    task->flags |= kFlagKilled;
    unschedule(&manager(), task);
    unregister_task(&manager(), task->id);
}

// The original inlines kill for each sibling, then calls itself on the sibling's first child (with the ECX it was
// given), then moves on to the next sibling (MOV ESI,[ESI+0x30], read after the recursion). A sibling killed already
// still has its children killed.
void kill_list(Task* first) {
    split::refuse_on_worker("task::kill_list (0x00011C20)");   // the task manager and the tree are shared (spec M25-D3)
    for (Task* t = first; t != nullptr; t = t->next.get()) {
        kill(t);
        kill_list(t->first_child.get());
    }
}

}  // namespace game::task
