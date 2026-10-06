// The spot group (graffiti.h): the task with vtable 0x001CA510 that makes spot tasks and other tasks from a list
// (constructor 0x00040330), and keeps each one's kind and task id. Its destructors 0x0003ED40 and 0x0003FE00, and the
// value it hands to its spot tasks, 0x0003EDA0 and 0x0003EDF0.
#include "crt/malloc.h"
#include "game/global.h"
#include "graffiti/graffiti.h"
#include "task/task.h"

namespace game::graffiti {

// 0x0003ED40, thiscall with no stack argument. The MSVC exception frame (PUSH -1; PUSH 0x001871A8; MOV FS:[0],ESP) is
// not kept (spec M12-D7): nothing in it throws. The class's vtable goes back in, the member table is freed (0x0004A900)
// when there is one, then the root class's destructor runs (0x00011000). The original returns what 0x00011000 leaves in
// EAX; its one caller, 0x0003FE00, overwrites EAX (MOV EAX,ESI).
void destroy_spot_group(SpotGroup* self) {
    self->task.vtable = kSpotGroupVtable;
    if (self->members != 0) crt::free(self->members);
    task::destroy(&self->task);
}

// 0x0003FE00, thiscall (RET 4): MSVC's scalar deleting destructor, the vtable's slot 0. Destroys the group, frees it
// when bit 0 of `flags` is set (TEST BYTE PTR [ESP+8],1), and returns it.
SpotGroup* delete_spot_group(SpotGroup* self, uint32_t flags) {
    destroy_spot_group(self);
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

// 0x0003EDA0, thiscall (RET 4). For each member (the count read again after each, CMP ESI,[EDI+0x54], unsigned), a
// kind-0 member's task, looked up by id in the game's manager (0x000128C0), gets `value` at +0x60 (SpotTask's
// group_value); a missing task is skipped. The original leaves the count in EAX; its one caller, 0x0003EDF0, returns
// it to 0x000585E0, which overwrites EAX (0x0005B12D) before reading it.
void set_group_value(SpotGroup* self, uint32_t value) {
    for (uint32_t i = 0; i < self->member_count; ++i) {
        const GroupMember& member = global<GroupMember>(self->members + i * uint32_t(sizeof(GroupMember)));
        if (member.kind != 0) continue;
        const xmem::GuestAddr found = task::find_in_game(member.id);
        if (found != 0) global<SpotTask>(found).group_value = value;
    }
}

// 0x0003EDF0, cdecl (id, value): the group is task `id` in the game's manager; nothing happens when there is none.
void set_group_value_by_id(int32_t id, uint32_t value) {
    const xmem::GuestAddr group = task::find_in_game(id);
    if (group != 0) set_group_value(&global<SpotGroup>(group), value);
}

}  // namespace game::graffiti
