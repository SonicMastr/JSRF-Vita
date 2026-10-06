// The collision world's entry list and block release (collision.h): 0x000162A0 and 0x00019760.
#include "collision/collision.h"
#include "crt/malloc.h"
#include "game/global.h"

namespace game::collision {

// MOV EDX,[ECX+0x20]; MOV [EDX],entry: the entry goes where the last link points. Then, in this order: the entry's
// next (+0x20) = 0, the world's last link = &entry->next, its own list's head (+0x0C) = 0 and last link (+0x10) =
// &own_first, and +0x14, +0x18, +0x1C = 0. EAX keeps the entry.
Entry* add_entry(World* self, Entry* entry) {
    const xmem::GuestAddr address = xmem::guest(entry);
    global<xmem::GuestAddr>(self->first_list_last_link) = address;
    entry->next = xmem::GuestPtr<Entry>();
    self->first_list_last_link = address + uint32_t(offsetof(Entry, next));
    entry->own_first = 0;
    entry->own_last_link = address + uint32_t(offsetof(Entry, own_first));
    entry->value_0x14 = 0;
    entry->value_0x18 = 0;
    entry->value_0x1C = 0;
    return entry;
}

// PUSH [ESP+4]; CALL 0x0004A900 (the JMP thunk to _free); POP ECX; RET 4.
void free_block(xmem::GuestAddr block) {
    crt::free(block);
}

}  // namespace game::collision
