// Making and removing a spot (graffiti.h): 0x0003EE90 and 0x0003F280. A spot is one heap block that holds the spot, its
// own copy of its definition with the copy's slot definitions and parts, then the spot's slots and parts.
#include <cstddef>
#include <cstring>

#include "crt/malloc.h"
#include "game/global.h"
#include "game/kernel.h"
#include "graffiti/graffiti.h"
#include "progress/progress.h"

namespace game::graffiti {
namespace {

using xmem::GuestAddr;

constexpr uint32_t kPointsSize = uint32_t(sizeof(SpotPoints));   // 0x50: MOV ECX,0x14 dwords
constexpr uint32_t kPlanesSize = uint32_t(sizeof(draw::Volume));  // 0x90: MOV ECX,0x24 dwords
constexpr uint32_t kMatrixSize = 0x40;                           // MOV ECX,0x10 dwords

// The block's size (0x0003EE90's start): per slot a slot definition and a slot (IMUL ESI,ESI,0x160), the spot and the
// definition's header (ADD ESI,0x1D0 = 0x118 + 0xB8), and each part twice: the copy's and the spot's (ADD ESI,0xA0,
// 0x120, 0x80). All in 32 bits, so a huge count wraps.
uint32_t block_size(const SpotDefinition& definition) {
    uint32_t size = definition.slot_count * uint32_t(sizeof(SlotDefinition) + sizeof(SpotSlot)) +
                    uint32_t(sizeof(Spot) + sizeof(SpotDefinition));
    if (definition.points != 0) size += 2 * kPointsSize;
    if (definition.planes != 0) size += 2 * kPlanesSize;
    if (definition.matrix != 0) size += 2 * kMatrixSize;
    return size;
}

// Copies `size` bytes of the part at `from` to `to` when `from` is set, storing `to` in `field`; returns where the next
// part goes.
GuestAddr copy_part(GuestAddr from, GuestAddr to, uint32_t size, GuestAddr& field) {
    if (from == 0) return to;
    field = to;
    std::memcpy(xmem::host<uint8_t>(to), xmem::host<uint8_t>(from), size);
    return to + size;
}

// Appends `spot` to a list whose last link is `last_link`, through the spot's links at `links` (back link, then next):
// *last_link = spot; back link = last_link; last_link = &next; next = 0 (the TAILQ append of 0x0003F1D3-0x0003F250).
void append(GuestAddr& last_link, GuestAddr spot, uint32_t links) {
    global<GuestAddr>(last_link) = spot;
    global<GuestAddr>(spot + links) = last_link;
    last_link = spot + links + 4;
    global<GuestAddr>(last_link) = 0;
}

// Takes a spot out of a list through its links at `links` (back link, then next), as 0x0003F280 does for each list:
// with a back link, *back = next, and the next element's back link becomes the spot's, or, for the last element, the
// list's last link becomes the spot's back link. A spot with no back link is left in the list.
void unlink(GuestAddr spot, uint32_t links, GuestAddr& last_link) {
    const GuestAddr back = global<GuestAddr>(spot + links);
    if (back == 0) return;
    global<GuestAddr>(back) = global<GuestAddr>(spot + links + 4);
    const GuestAddr next = global<GuestAddr>(spot + links + 4);
    if (next != 0) global<GuestAddr>(next + links) = global<GuestAddr>(spot + links);
    else last_link = global<GuestAddr>(spot + links);
}

}  // namespace

// 0x0003EE90, thiscall (RET 0x20), in the original's order:
// 1. malloc (0x0004A8F0) the block and zero it (REP STOSD, then STOSB for the size's low two bits). A null block
//    would be written through, so it stops the program.
// 2. The definition's copy at +0x118: the bounds (0x24 dwords), +0x90, +0x94, +0x98 and +0xA4 (not +0xA8), its slots'
//    address (+0xB8) and the count, then each slot definition (0x2A dwords; the bound is the copy's count, read again
//    each pass), then the parts the definition has, each stored in the copy.
// 3. The spot: the definition's copy, its slots after the copy's parts, the arguments, the key (the serial << 4),
//    active 1, owner and team -1; the time argument times 60.0f is computed once on the x87 (FLD, FMUL [0x001CA550])
//    and stored as a float twice (FST, FSTP).
// 4. The marks: from the progress object's stage slots (0x0003A340, halves 0 and 1, the stage and index read again for
//    the second call) when neither the stage nor the index is -1, else -1 for both; then +0xB4 = -1 and both copies.
// 5. Each slot's +0x90, +0xAC, +0xB0 and +0xB4 cleared (the bound read again each pass), then the spot's parts after
//    its slots, for the parts the *original* definition has.
// 6. Appended to its bucket, the spot list and the second list; placed by the current matrix (0x0003EA80); the serial
//    incremented. Returns the spot's key (MOV EAX,[EBX+0x9C]).
uint32_t make_spot(Registry* self, const SpotDefinition* definition, uint32_t stage, uint32_t index,
                   uint32_t uncounted, float time, uint32_t value_d0, uint32_t owner_id, uint32_t value_e0) {
    const uint32_t size = block_size(*definition);
    const GuestAddr address = crt::malloc(size);
    if (address == 0) unreachable("0x0003EE90: malloc returned 0 for a spot (REP STOSD would write to address 0)");
    std::memset(xmem::host<uint8_t>(address), 0, size);

    // 2. The definition's copy.
    const GuestAddr copy_address = address + uint32_t(sizeof(Spot));
    SpotDefinition& copy = global<SpotDefinition>(copy_address);
    std::memcpy(&copy.bounds, &definition->bounds, sizeof(draw::Volume));
    copy.value_0x90 = definition->value_0x90;
    copy.value_0x94 = definition->value_0x94;
    copy.value_0x98 = definition->value_0x98;
    copy.value_0xa4 = definition->value_0xa4;
    const uint32_t slot_count = definition->slot_count;
    copy.slots = copy_address + uint32_t(sizeof(SpotDefinition));
    copy.slot_count = slot_count;
    for (uint32_t i = 0; i < copy.slot_count; ++i) {
        const uint32_t offset = i * uint32_t(sizeof(SlotDefinition));
        std::memcpy(xmem::host<uint8_t>(copy.slots + offset), xmem::host<uint8_t>(definition->slots + offset),
                    sizeof(SlotDefinition));
    }
    GuestAddr part = copy.slots + copy.slot_count * uint32_t(sizeof(SlotDefinition));
    part = copy_part(definition->points, part, kPointsSize, copy.points);
    part = copy_part(definition->planes, part, kPlanesSize, copy.planes);
    part = copy_part(definition->matrix, part, kMatrixSize, copy.matrix);

    // 3. The spot. x87 at 53 bits: the product of two floats is exact in a double, rounded once by each store.
    const double scaled = double(time) * double(kTimeScale);
    Spot& spot = global<Spot>(address);
    spot.definition = copy_address;
    spot.slots = part;
    spot.stage = stage;
    spot.index_in_stage = index;
    spot.slot_count = copy.slot_count;
    part += spot.slot_count * uint32_t(sizeof(SpotSlot));
    spot.key = self->next_serial << 4;
    spot.active = 1;
    spot.definition_value = copy.value_0xa4;
    spot.scaled_time[0] = float(scaled);
    spot.value_0xd0 = value_d0;
    spot.scaled_time[1] = float(scaled);
    spot.owner_id = owner_id;
    spot.uncounted = uncounted;
    spot.value_0xe0 = value_e0;
    spot.part_answers = 0;
    spot.owner = 0xFFFFFFFFu;
    spot.owner_team = 0xFFFFFFFFu;

    // 4. The marks.
    if (stage != 0xFFFFFFFFu && index != 0xFFFFFFFFu) {
        progress::Progress& saved = global<progress::Progress>(progress::kProgress);
        spot.marks = progress::stage_slot(&saved, stage, index, 0);
        spot.marks_2 = progress::stage_slot(&saved, spot.stage, spot.index_in_stage, 1);
    } else {
        spot.marks = 0xFFFFFFFFu;
        spot.marks_2 = 0xFFFFFFFFu;
    }
    spot.value_0xb4 = 0xFFFFFFFFu;
    spot.marks_at_creation = spot.marks;
    spot.marks_2_at_creation = spot.marks_2;

    // 5. The slots and the spot's parts.
    for (uint32_t i = 0; i < spot.slot_count; ++i) {
        SpotSlot& slot = global<SpotSlot>(spot.slots + i * uint32_t(sizeof(SpotSlot)));
        slot.value_0x90 = 0;
        slot.value_0xac = 0;
        slot.value_0xb0 = 0;
        slot.value_0xb4 = 0;
    }
    if (definition->points != 0) {
        spot.points = part;
        part += kPointsSize;
    }
    if (definition->planes != 0) {
        spot.planes = part;
        part += kPlanesSize;
    }
    if (definition->matrix != 0) spot.matrix = part;

    // 6. The lists, the placing and the serial.
    append(self->bucket_last_link[spot.key & 0xFF], address, uint32_t(offsetof(Spot, bucket_link)));
    append(self->spots.last_link, address, uint32_t(offsetof(Spot, spots_link)));
    append(self->second_list.last_link, address, uint32_t(offsetof(Spot, second_link)));
    place_spot(self, &spot);
    self->next_serial += 1;
    return spot.key;
}

// 0x0003F280, thiscall (RET 4). The lookup of 0x0003E720, inlined; a missing key returns. A found spot's marks go to
// the progress object first (0x0003A3A0, halves 0 and 1, as 0x0003E930 does) when neither its stage nor its index is
// -1; then it leaves its bucket, the spot list and the second list, each only when its back link is set, and is freed
// (0x0004A900). No caller reads EAX (the call sites in symbols/calls.csv load it or another register first).
void remove_spot(Registry* self, uint32_t key) {
    Spot* found = find_spot(self, key);
    if (found == nullptr) return;
    const GuestAddr address = xmem::guest(found);
    if (found->stage != 0xFFFFFFFFu && found->index_in_stage != 0xFFFFFFFFu) {
        progress::Progress& saved = global<progress::Progress>(progress::kProgress);
        progress::set_stage_slot(&saved, found->stage, found->index_in_stage, 0, found->marks);
        progress::set_stage_slot(&saved, found->stage, found->index_in_stage, 1, found->marks_2);
    }
    unlink(address, uint32_t(offsetof(Spot, bucket_link)), self->bucket_last_link[key & 0xFF]);
    unlink(address, uint32_t(offsetof(Spot, spots_link)), self->spots.last_link);
    unlink(address, uint32_t(offsetof(Spot, second_link)), self->second_list.last_link);
    crt::free(address);
}

}  // namespace game::graffiti
