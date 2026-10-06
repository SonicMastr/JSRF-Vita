// The light's task methods (game/src/text/text.h): its constructor, destructor and deleting destructor. The light is a
// task (the root class, game/src/task/) with a colour and a direction.
#include "crt/malloc.h"
#include "task/task.h"
#include "text/printer_memory.h"
#include "text/text.h"

namespace game::text {

// 0x0003E5F0: the three stack arguments are pushed again in their order for 0x00012100, then the vtable, the three
// direction dwords (+0x4C, +0x50, +0x54) and the colour (+0x44) are stored with integer MOVs. MOV EAX,ESI.
Light* construct_light(Light* self, task::Task* parent, int32_t id, uint32_t flags) {
    task::construct(&self->task, parent, id, flags);
    self->task.vtable = kLightVtable;
    detail::set_bits(self->direction.x, kLightDirectionBits[0]);
    detail::set_bits(self->direction.y, kLightDirectionBits[1]);
    detail::set_bits(self->direction.z, kLightDirectionBits[2]);
    self->colour = kLightColour;
    return self;
}

// 0x0003E420: MOV [ECX],0x001CA4C8; JMP 0x00011000. The root class's destructor then stores its own vtable.
xmem::GuestAddr destroy_light(Light* self) {
    self->task.vtable = kLightVtable;
    return task::destroy(&self->task);
}

// 0x0003E640: the destructor (CALL 0x0003E420), then TEST byte ptr [ESP+8],1 and the free thunk 0x0004A900 for bit 0.
Light* delete_light(Light* self, uint32_t flags) {
    destroy_light(self);
    if ((flags & 1) != 0) crt::free(xmem::guest(self));
    return self;
}

}  // namespace game::text
