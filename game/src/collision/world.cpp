// The collision world's entry lists and block release (collision.h): the seven appends 0x00016200-0x00016320 and
// 0x00019760.
#include "collision/collision.h"
#include "crt/malloc.h"
#include "game/global.h"
#include "split/split.h"

namespace game::collision {
namespace {

// MOV EDX,[ECX+offset]; MOV [EDX],item: the item goes where the list's last link points. Then its next link (at
// `next`) = 0 and the world's last link = the next link's address, in this order, as every append does. On the split
// worker (spec M25-D2) the item goes on the worker's staged chain for list `list`, which the merge splices onto the
// world's list; the world is not touched.
void append_item(World* self, uint32_t list, xmem::GuestAddr item, xmem::GuestAddr next) {
    if (split::on_worker()) {
        split::stage_append(xmem::guest(self), list, item, next);
        global<xmem::GuestAddr>(next) = 0;
        return;
    }
    xmem::GuestAddr& last_link = *xmem::host<xmem::GuestAddr>(xmem::guest(self) + kListLastLinkOffsets[list]);
    global<xmem::GuestAddr>(last_link) = item;
    global<xmem::GuestAddr>(next) = 0;
    last_link = next;
}

// 0x00016200/0x00016220/0x00016240: the append, then ADD EAX,4 leaves the next link's address in EAX.
xmem::GuestAddr add_node(World* self, uint32_t list, Node* node) {
    const xmem::GuestAddr address = xmem::guest(node);
    const xmem::GuestAddr next = address + uint32_t(offsetof(Node, next));
    append_item(self, list, address, next);
    return next;
}

// 0x000162A0/0x000162E0/0x00016320, which differ only in the last link's offset: the append, then the entry's own
// list's head (+0x0C) = 0 and last link (+0x10) = &own_first, and +0x14, +0x18, +0x1C = 0. EAX keeps the entry.
Entry* add_entry_at(World* self, uint32_t list, Entry* entry) {
    const xmem::GuestAddr address = xmem::guest(entry);
    append_item(self, list, address, address + uint32_t(offsetof(Entry, next)));
    entry->own_first = 0;
    entry->own_last_link = address + uint32_t(offsetof(Entry, own_first));
    entry->value_0x14 = 0;
    entry->value_0x18 = 0;
    entry->value_0x1C = 0;
    return entry;
}

}  // namespace

xmem::GuestAddr add_node_to_list_0(World* self, Node* node) {
    return add_node(self, 0, node);
}

xmem::GuestAddr add_node_to_list_1(World* self, Node* node) {
    return add_node(self, 1, node);
}

xmem::GuestAddr add_node_to_list_2(World* self, Node* node) {
    return add_node(self, 2, node);
}

// 0x00016260: MOV EDX,[ECX+0xC]; MOV [EDX],record; then +4 = value, +0x20..+0x3C = 0 in address order, the next link
// (+0x40) = 0 and the last link = its address (ADD EAX,0x40; MOV [EAX],EDX; MOV [ECX+0xC],EAX). The value and the
// cleared block are stored after the append here: the append's other stores are the previous record's next link (or
// the head), the record's +0x40 and the world, none of them in +0x04..+0x3F of the record, so memory ends the same.
xmem::GuestAddr add_record_to_list_3(World* self, Record* record, uint32_t value) {
    const xmem::GuestAddr address = xmem::guest(record);
    const xmem::GuestAddr next = address + uint32_t(offsetof(Record, next));
    append_item(self, 3, address, next);
    record->value = value;
    for (uint32_t& word : record->cleared) word = 0;
    return next;
}

Entry* add_entry(World* self, Entry* entry) {
    return add_entry_at(self, 4, entry);
}

Entry* add_entry_to_list_5(World* self, Entry* entry) {
    return add_entry_at(self, 5, entry);
}

Entry* add_entry_to_list_6(World* self, Entry* entry) {
    return add_entry_at(self, 6, entry);
}

// PUSH [ESP+4]; CALL 0x0004A900 (the JMP thunk to _free); POP ECX; RET 4.
void free_block(xmem::GuestAddr block) {
    crt::free(block);
}

}  // namespace game::collision
