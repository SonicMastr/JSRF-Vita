// The spot task's tracking table (graffiti.h): 0x0003EBC0, a __thiscall method with no stack argument of the task
// class with vtable 0x001CA558, called from that vtable's slot 3 (0x000402C0) when its argument is 0. The table holds up
// to four entries keyed by the main loop's tracked id: an entry that is there gets its distance from the tracked
// object to the task's object; a new one gets the next entry, with a distance of 1000 and, per slot of the task's spot,
// 1.0 when the slot holds no mark.
#include <cstring>

#include "game/global.h"
#include "game/kernel.h"
#include "graffiti/graffiti.h"
#include "math/math.h"

namespace game::graffiti {
namespace {

using xmem::GuestAddr;

constexpr uint32_t kMaxEntries = 4;                 // CMP EDX, 4; JAE (0x0003EBFA)
constexpr uint32_t kFarDistanceBits = 0x447A0000;   // 1000.0f, a new entry's distance (0x0003EC66)
constexpr uint32_t kOneBits = 0x3F800000;           // 1.0f, an empty slot's value (0x0003ECBA)

// The original addresses the entries as this + 0x94 + index * 0x3C, and a slot's float as
// this + 0xA8 + (entry_count * 15 + slot) * 4, both in 32-bit arithmetic with no bound; guest addresses keep that
// (a spot with more than 10 slots writes past its entry, into the next one or the count).
TrackedEntry& entry_at(GuestAddr self, uint32_t index) {
    return *xmem::host<TrackedEntry>(self + 0x94 + index * uint32_t(sizeof(TrackedEntry)));
}

MainLoop& main_loop() {
    return *xmem::host<MainLoop>(global<GuestAddr>(kMainLoopPointer));
}

// The not-found path, 0x0003EBFA-0x0003ED34: the main loop is read through its pointer again for each field.
void add_entry(SpotTask* self) {
    const GuestAddr task = xmem::guest(self);
    entry_at(task, self->entry_count).in_use = 1;
    entry_at(task, self->entry_count).id = main_loop().tracked_id;
    entry_at(task, self->entry_count).value = main_loop().tracked_value;
    entry_at(task, self->entry_count).cleared = 0;
    std::memcpy(&entry_at(task, self->entry_count).distance, &kFarDistanceBits, 4);   // MOV of the bits

    // The lookup of 0x0003E720, inlined on the registry's buckets (0x002314B8 + the key's low byte * 4).
    const Spot* spot = find_spot(&global<Registry>(kRegistry), self->spot_key);
    if (spot == nullptr) {
        // XOR EDI, EDI; MOV ECX, [EDI+0x98]: the original reads address 0x98, which no Xbox title maps.
        unreachable("0x0003EBC0: the spot task's key is not in the registry (the original reads address 0x98)");
    }
    // Each step reads the marks, the entry count and the slot count again, as the original does: a slot written past
    // the entry can land on the count (+0x184).
    for (uint32_t slot = 0, shift = 0; slot < spot->slot_count; ++slot, shift += 3) {
        const uint32_t mark = (spot->marks >> (shift & 31)) & 7;   // SHR by CL: the count masked to 5 bits
        const GuestAddr address = task + 0xA8 + (self->entry_count * 15 + slot) * 4;
        *xmem::host<uint32_t>(address) = mark == kNoMark ? kOneBits : 0;
    }
    self->entry_count += 1;
}

}  // namespace

void track_current_object(SpotTask* self) {
    const GuestAddr task = xmem::guest(self);
    const uint32_t count = self->entry_count;
    if (count != 0) {
        // The main loop and its tracked id are read once, before the search; the count bounds every step.
        const MainLoop& loop = main_loop();
        const uint32_t id = loop.tracked_id;
        for (uint32_t index = 0; index < self->entry_count; ++index) {
            if (entry_at(task, index).id != id) continue;
            // LEA ESI, [ECX+EAX+0x94]; TEST ESI, ESI; JE: the entry's address is 0 only for a task at the top of the
            // address space, where the original would go on to add an entry.
            if (task + 0x94 + index * uint32_t(sizeof(TrackedEntry)) == 0) {
                unreachable("0x0003EBC0: a tracking entry at address 0");
            }
            const Vector3* object = xmem::host<Vector3>(self->object + 0x90);
            const Vector3* tracked = xmem::host<Vector3>(loop.tracked_object + 0x44);
            entry_at(task, index).distance = math::distance(tracked, object);   // 0x0014C530 (ECX, EDX); FSTP
            return;
        }
    }
    if (count >= kMaxEntries) return;   // the count read on entry (EDX)
    add_entry(self);
}

}  // namespace game::graffiti
