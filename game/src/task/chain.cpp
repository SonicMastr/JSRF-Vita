// Chains of children by id (task.h): 0x000607B0.
#include "task/task.h"

namespace game::task {
namespace {

// The first child of `parent` whose chain_id is `id`, following first_child (+0x28) and next (+0x30); null if none.
ChainedTask* find_child(const Task* parent, uint32_t id) {
    for (Task* child = parent->first_child.get(); child != nullptr; child = child->next.get()) {
        ChainedTask* chained = xmem::host<ChainedTask>(xmem::guest(child));
        if (chained->chain_id == id) return chained;
    }
    return nullptr;
}

}  // namespace

// The original searches for `id` from the first child; at the end of the children it returns EAX = 0. A match gets
// chain_state = 0, and its next_chain_id (EAX) is the next id: 0 ends the chain (EAX = 0). Before going on, a second
// loop checks that some child has that id, and returns it (still in EAX) when none has; when one has, the first loop
// runs again from the first child with the new id, so it finds the same child the check found.
uint32_t clear_chain(Task* self, uint32_t id) {
    for (;;) {
        ChainedTask* found = find_child(self, id);
        if (found == nullptr) return 0;
        found->chain_state = 0;
        const uint32_t next_id = found->next_chain_id;
        if (next_id == 0) return 0;
        if (find_child(self, next_id) == nullptr) return next_id;
        id = next_id;
    }
}

}  // namespace game::task
