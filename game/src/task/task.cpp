// The task's constructor, destructor and place in the tree (task.h): 0x00012100, 0x00011000, 0x00011B60 and
// 0x00012020. Every store is in the original's order; where the original reads a field again after a store, so does
// this code (it reads the field, not a copy).
#include "game/global.h"
#include "game/kernel.h"
#include "split/split.h"
#include "task/task.h"

namespace game::task {
namespace {

using xmem::GuestPtr;

GuestPtr<Task> pointer_to(Task* task) {
    return GuestPtr<Task>::from(task);
}

}  // namespace

TaskManager& manager() {
    return *global<GuestPtr<TaskManager>>(kManagerPointer);
}

// MOV [ESI],0x001C4390; then 0x00012870 (register_task) on the manager with (id, this), before any other field is
// written. The four tree links are cleared, +8 and +4 stored, and the task attached; +0x14, +0x0C and the manager's
// count (MOV ECX,[EAX+0x87E8]; INC ECX; MOV [EAX+0x87E8],ECX) come last.
Task* construct(Task* self, Task* parent, int32_t id, uint32_t flags) {
    split::refuse_on_worker("task::construct (0x00012100)");   // the task manager and the tree are shared (spec M25-D3)
    self->vtable = kTaskVtable;
    register_task(&manager(), id, self);
    self->parent = GuestPtr<Task>();
    self->first_child = GuestPtr<Task>();
    self->previous = GuestPtr<Task>();
    self->next = GuestPtr<Task>();
    self->id = id;
    self->flags = flags;
    attach(self, parent);
    self->value_0x14 = 0;
    self->value_0x0C = 1;
    manager().task_count += 1;   // 32-bit wrap
    return self;
}

// EDX = previous and EAX = next are read before the vtable store. With a previous sibling, the next one (if any) gets
// it as its previous, and the previous one gets the next (both read again, MOV EAX,[ECX+0x2C]; MOV ECX,[ECX+0x30]).
// Without one the task was first: the next one (if any) becomes first, in the parent's first_child or, for a root
// task, in the manager's first_root (the next read again, MOV EDX,[ECX+0x30]). DEC [manager+0x87E8] on every path,
// which leaves the manager's address in EAX.
xmem::GuestAddr destroy(Task* self) {
    split::refuse_on_worker("task::destroy (0x00011000)");   // the task manager and the tree are shared (spec M25-D3)
    Task* const previous = self->previous.get();
    Task* const next = self->next.get();
    self->vtable = kTaskVtable;
    if (previous != nullptr) {
        if (next != nullptr) next->previous = self->previous;
        self->previous->next = self->next;
    } else {
        if (next != nullptr) next->previous = GuestPtr<Task>();
        if (self->parent) self->parent->first_child = self->next;
        else manager().first_root = self->next;
    }
    manager().task_count -= 1;   // 32-bit wrap
    return global<xmem::GuestAddr>(kManagerPointer);
}

// MOV EAX,first; follows +0x30 while it is set; then last->next = this, this->previous = last, this->parent = parent.
void append_sibling(Task* self, Task* first, Task* parent) {
    split::refuse_on_worker("task::append_sibling (0x00011B60)");   // the task manager and the tree are shared (spec M25-D3)
    Task* last = first;
    while (last->next) last = last->next.get();
    last->next = pointer_to(self);
    self->previous = pointer_to(last);
    self->parent = pointer_to(parent);
}

// With a parent, the original inlines append_sibling's walk and stores (in the same order). Without one, the root
// task is the manager's slot 0 (0x000128C0 with id 0): the original reads its +0x28 unchecked, so an empty slot 0
// while the root list is not empty would fault there.
void attach(Task* self, Task* parent) {
    split::refuse_on_worker("task::attach (0x00012020)");   // the task manager and the tree are shared (spec M25-D3)
    if (parent != nullptr) {
        if ((parent->flags & kFlagsChildrenNotScheduled) != 0) self->flags |= kFlagNotScheduled;
        if (parent->first_child) {
            append_sibling(self, parent->first_child.get(), parent);
        } else {
            parent->first_child = pointer_to(self);
            self->parent = pointer_to(parent);
        }
        schedule(&manager(), self);
        return;
    }
    if (manager().first_root) {
        Task* const root = find_task(&manager(), 0);
        if (root == nullptr)
            unreachable("0x00012020: root tasks but no task in slot 0 (the original reads address 0x28 and faults)");
        if (root->first_child) {
            append_sibling(self, root->first_child.get(), root);
        } else {
            root->first_child = pointer_to(self);
            self->parent = pointer_to(root);
        }
    } else {
        manager().first_root = pointer_to(self);
        self->parent = GuestPtr<Task>();
    }
    schedule(&manager(), self);
}

}  // namespace game::task
