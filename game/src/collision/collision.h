#pragma once
// The collision world (survey docs/superpowers/notes/2026-10-06-m12-frontier-survey.md §3.2, group 7): the global
// object at 0x0022FCE8. Its constructor 0x00016040 (from the static initialiser 0x0018AD00) allocates nine pools and
// sets up two 256-bucket hash tables, out to +0x10A8; 0x000161B0 resets its seven entry lists.
//
// An entry list is a singly linked list with a pointer to its last link, as the task manager's run lists are: a head
// (`first`) and `last_link`, the address of the dword the next entry's address goes into (the last entry's `next`, or
// the head itself when the list is empty). 0x000161B0 pairs them so: last links +0x00, +0x04, +0x08, +0x0C with heads
// +0x10..+0x1C, and last links +0x20, +0x24, +0x28 with heads +0x2C, +0x30, +0x34. 0x000162A0, 0x000162E0 and
// 0x00016320 are one function for each of the last three; this area has the first.
//
// Methods are free functions whose first parameter is the world (spec M12-D8); each declaration names its convention.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::collision {

constexpr xmem::GuestAddr kWorld = 0x0022FCE8;

// What 0x000162A0 puts on a list: an entry with a list of its own (+0x0C, +0x10) and three counters it clears. The
// game embeds these in larger objects (callers pass `object + 0x64`, for example).
struct Entry {
    uint8_t unknown_0x00[0x0C];
    xmem::GuestAddr own_first;       // +0x0C: the head of the entry's own list, cleared
    xmem::GuestAddr own_last_link;   // +0x10: its last link, set to &own_first
    uint32_t value_0x14;             // +0x14..+0x1C: cleared
    uint32_t value_0x18;
    uint32_t value_0x1C;
    xmem::GuestPtr<Entry> next;      // +0x20: the next entry on the world's list
};
static_assert(offsetof(Entry, own_first) == 0x0C && offsetof(Entry, own_last_link) == 0x10 &&
                  offsetof(Entry, value_0x14) == 0x14 && offsetof(Entry, value_0x1C) == 0x1C &&
                  offsetof(Entry, next) == 0x20 && sizeof(Entry) == 0x24,
              "the fields 0x000162A0 writes: the last at +0x20");

struct World {
    uint8_t unknown_0x00[0x20];
    xmem::GuestAddr first_list_last_link;   // +0x20: the last link of the list headed at +0x2C
    uint8_t unknown_0x24[0x10AC - 0x24];
};
static_assert(offsetof(World, first_list_last_link) == 0x20, "0x000162A0's list (0x000161B0 pairs it with +0x2C)");
static_assert(sizeof(World) == 0x10AC, "the extent the constructor 0x00016040 writes: its last field is +0x10A8");

// 0x000162A0, thiscall (RET 4): appends `entry` to the world's list at +0x2C and gives it an empty list of its own and
// cleared counters. Returns the entry (EAX), which 19 callers return in turn.
Entry* add_entry(World* self, Entry* entry);
// 0x00019760, a thiscall on the world (callers load ECX with 0x0022FCE8) that never reads ECX: bound as stdcall
// (RET 4). Frees `block` (the CRT's free, through its thunk 0x0004A900).
void free_block(xmem::GuestAddr block);

}  // namespace game::collision
