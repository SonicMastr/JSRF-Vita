// The registry's counts over its spot list (graffiti.h): 0x0003E760-0x0003E8B0, five __thiscall methods with the same
// walk. Each skips a spot whose `uncounted` is nonzero or whose index in the stage is below 3 (unsigned, so -1 counts),
// and follows Spot::next_spot to the end of the list.
#include "graffiti/graffiti.h"

namespace game::graffiti {
namespace {

// The spot of guest address `address`.
const Spot& spot_at(xmem::GuestAddr address) {
    return *xmem::host<const Spot>(address);
}

// The test every count makes first: CMP [spot+0xC4], 0; JNE skip; CMP [spot+0xBC], 3; JB skip.
bool counted(const Spot& spot) {
    return spot.uncounted == 0 && spot.index_in_stage >= kFirstCountedIndex;
}

// Whether no slot below the spot's count holds kNoMark, in the marks `at_creation` selects (0x0003E7D2-0x0003E805,
// and the same loop in 0x0003E8B0). The marks dword is read again for every slot. Slot i's shift is 3i in CL, and SHR
// masks its count to 5 bits, so from slot 11 on the shift wraps (slot 11 reads bits 1 to 3): `& 31` keeps that, where
// C++'s shift by 32 or more would be undefined.
bool every_slot_marked(const Spot& spot, uint32_t at_creation) {
    uint32_t slot = 0;
    for (uint32_t shift = 0; slot < spot.slot_count; ++slot, shift += 3) {
        const uint32_t marks = at_creation != 0 ? spot.marks_at_creation : spot.marks;
        if (((marks >> (shift & 31)) & 7) == kNoMark) break;
    }
    return slot >= spot.slot_count;
}

}  // namespace

// 0x0003E760.
uint32_t count_spots(Registry* self) {
    uint32_t count = 0;
    for (xmem::GuestAddr s = self->spots.first; s != 0; s = spot_at(s).next_spot) {
        if (counted(spot_at(s))) ++count;
    }
    return count;
}

// 0x0003E7A0: the counted spots with every slot marked.
uint32_t count_marked_spots(Registry* self, uint32_t at_creation) {
    uint32_t count = 0;
    for (xmem::GuestAddr s = self->spots.first; s != 0; s = spot_at(s).next_spot) {
        if (counted(spot_at(s)) && every_slot_marked(spot_at(s), at_creation)) ++count;
    }
    return count;
}

// 0x0003E830 (RET 8): the counted spots `owner` owns. The second stack argument is never read; its callers push 0.
uint32_t count_owned_spots(Registry* self, uint32_t owner, uint32_t /*unused*/) {
    uint32_t count = 0;
    for (xmem::GuestAddr s = self->spots.first; s != 0; s = spot_at(s).next_spot) {
        if (counted(spot_at(s)) && spot_at(s).owner == owner) ++count;
    }
    return count;
}

// 0x0003E870: the counted spots of `team`.
uint32_t count_team_spots(Registry* self, uint32_t team) {
    uint32_t count = 0;
    for (xmem::GuestAddr s = self->spots.first; s != 0; s = spot_at(s).next_spot) {
        if (counted(spot_at(s)) && spot_at(s).owner_team == team) ++count;
    }
    return count;
}

// 0x0003E8B0: 0 at the first counted spot with an empty slot, else 1 (MOV EAX, 1 or XOR EAX, EAX: the whole EAX).
uint32_t all_spots_marked(Registry* self, uint32_t at_creation) {
    for (xmem::GuestAddr s = self->spots.first; s != 0; s = spot_at(s).next_spot) {
        if (counted(spot_at(s)) && !every_slot_marked(spot_at(s), at_creation)) return 0;
    }
    return 1;
}

}  // namespace game::graffiti
