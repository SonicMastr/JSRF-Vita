// The spot task's destructors (graffiti.h): 0x0003F760 and 0x0003FEA0, the vtable 0x001CA558's slot 0.
#include "crt/malloc.h"
#include "game/global.h"
#include "graffiti/graffiti.h"
#include "task/task.h"

namespace game::graffiti {

// 0x0003F760, thiscall with no stack argument. The MSVC exception frame is not kept (spec M12-D7). The class's vtable
// goes back in; the task's spot is removed from the registry 0x002314B0 (0x0003F280, which saves its marks and frees
// it); when chain_id is not negative (TEST EAX,EAX; JL) and task 0xE8 exists (0x000128C0), that task's chain of
// children from chain_id is cleared (0x000607B0); then the root class's destructor runs (0x00011000). The one caller,
// 0x0003FEA0, overwrites EAX.
void destroy_spot_task(SpotTask* self) {
    self->task.vtable = kSpotTaskVtable;
    remove_spot(&global<Registry>(kRegistry), self->spot_key);
    if (self->chain_id >= 0) {
        const xmem::GuestAddr owner = task::find_in_game(kChainOwnerTask);
        if (owner != 0) task::clear_chain(&global<task::Task>(owner), uint32_t(self->chain_id));
    }
    task::destroy(&self->task);
}

// 0x0003FEA0, thiscall (RET 4): MSVC's scalar deleting destructor. Destroys the task, frees it when bit 0 of `flags`
// is set, and returns it.
SpotTask* delete_spot_task(SpotTask* self, uint32_t flags) {
    destroy_spot_task(self);
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

}  // namespace game::graffiti
