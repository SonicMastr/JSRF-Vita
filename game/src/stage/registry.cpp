// The position registry (registry.h).
#include "stage/registry.h"

#include <cstring>

#include "crt/malloc.h"
#include "math/math.h"

namespace game::stage {
namespace {

RegistryEntry* entry_at(GuestAddr address) {
    return xmem::host<RegistryEntry>(address);
}

RegistryListener* listener_at(GuestAddr address) {
    return xmem::host<RegistryListener>(address);
}

// The bucket of an id, and the walk the lookups make: from the bucket's first entry along the list link (+0x54) to the
// entry with that id (0x0006DB80, 0x0006DEB0, 0x0006DF30, 0x0006DFC0, and the end of 0x0006DBE0).
GuestAddr locate(const PositionRegistry* self, uint32_t id) {
    for (GuestAddr entry = self->bucket_first[id & 0xFF]; entry != 0; entry = entry_at(entry)->next) {
        if (entry_at(entry)->id == id) return entry;
    }
    return 0;
}

}  // namespace

// 0x0006DA80..0x0006DADE.
PositionRegistry* construct_position_registry(PositionRegistry* self) {
    self->first_entry = 0;
    self->entry_tail_link = xmem::guest(&self->first_entry);
    self->vtable = kPositionRegistryVtable;
    for (uint32_t bucket = 0; bucket < kRegistryBuckets; ++bucket) {
        self->bucket_first[bucket] = 0;
        self->bucket_last_link[bucket] = xmem::guest(&self->bucket_first[bucket]);
    }
    self->first_listener = 0;
    self->listener_tail_link = xmem::guest(&self->first_listener);
    self->next_id = 1;
    return self;
}

// 0x0006DAE0..0x0006DB78.
uint32_t add_entry(PositionRegistry* self, uint32_t bit, uint32_t flag, uint32_t owner, uint32_t group) {
    const GuestAddr address = crt::malloc(sizeof(RegistryEntry));
    std::memset(xmem::host<uint8_t>(address), 0, sizeof(RegistryEntry));   // REP STOSD, 0x17 dwords
    RegistryEntry* entry = entry_at(address);
    entry->bit = bit;
    entry->id = self->next_id;
    ++self->next_id;
    entry->owner = owner;
    entry->flag = flag;
    entry->group = group;
    entry->active = 1;
    // Into its bucket (the bucket's last link gets the entry; the entry remembers that link; the bucket's last link
    // becomes the entry's own hash_next) and onto the list the same way.
    const uint32_t bucket = entry->id & 0xFF;
    *xmem::host<GuestAddr>(self->bucket_last_link[bucket]) = address;
    entry->hash_prev_link = self->bucket_last_link[bucket];
    self->bucket_last_link[bucket] = address + uint32_t(offsetof(RegistryEntry, hash_next));
    *xmem::host<GuestAddr>(self->entry_tail_link) = address;
    entry->prev_link = self->entry_tail_link;
    self->entry_tail_link = address + uint32_t(offsetof(RegistryEntry, next));
    return entry->id;
}

// 0x0006DB80..0x0006DBA1.
GuestAddr find_entry(const PositionRegistry* self, uint32_t id) {
    return locate(self, id);
}

// 0x0006DEB0..0x0006DED9.
void set_entry_active(PositionRegistry* self, uint32_t id, uint32_t value) {
    const GuestAddr entry = locate(self, id);
    if (entry != 0) entry_at(entry)->active = value;
}

// 0x0006DF30..0x0006DFB0.
void remove_entry(PositionRegistry* self, uint32_t id) {
    const GuestAddr address = locate(self, id);
    if (address == 0) return;
    RegistryEntry* entry = entry_at(address);
    // Out of its bucket.
    *xmem::host<GuestAddr>(entry->hash_prev_link) = entry->hash_next;
    if (entry->hash_next != 0) {
        entry_at(entry->hash_next)->hash_prev_link = entry->hash_prev_link;
    } else {
        self->bucket_last_link[entry->id & 0xFF] = entry->hash_prev_link;
    }
    // Out of the list, then freed.
    *xmem::host<GuestAddr>(entry->prev_link) = entry->next;
    if (entry->next != 0) {
        entry_at(entry->next)->prev_link = entry->prev_link;
        crt::free(address);
    } else {
        self->entry_tail_link = entry->prev_link;
        crt::free(address);
    }
}

// 0x0006DFC0..0x0006DFF6.
void set_entry_position(PositionRegistry* self, uint32_t id, const uint32_t* position) {
    const GuestAddr entry = locate(self, id);
    if (entry == 0) return;
    std::memcpy(&entry_at(entry)->position, position, sizeof(Vector3));   // three dwords
}

// 0x0006DBB0..0x0006DBDD.
void clear_listeners(PositionRegistry* self) {
    self->first_listener = 0;
    self->listener_tail_link = xmem::guest(&self->first_listener);
    for (GuestAddr entry = self->first_entry; entry != 0; entry = entry_at(entry)->next) {
        entry_at(entry)->first_count = 0;
        entry_at(entry)->second_count = 0;
    }
}

// 0x0006DBE0..0x0006DEA4.
void match_listeners(PositionRegistry* self) {
    for (GuestAddr listener_address = self->first_listener; listener_address != 0;
         listener_address = listener_at(listener_address)->next) {
        RegistryListener* listener = listener_at(listener_address);
        // 0x0006DC00..0x0006DC63: the half angle's cosine, the two best distances (1000.0f each) and the listener's line.
        const float cosine_of_half = math::cos_of(listener->angle >> 1);   // SAR ECX,1; 0x0014C640
        float best_line_distance = 1000.0f, best_along = 1000.0f;
        math::Segment line = {};
        std::memcpy(&line.start, &listener->line_start, sizeof(Vector3));
        std::memcpy(&line.direction, &listener->line_direction, sizeof(Vector3));
        uint32_t best = 0xFFFFFFFFu;   // OR EBX,-1
        for (GuestAddr entry_address = self->first_entry; entry_address != 0; entry_address = entry_at(entry_address)->next) {
            RegistryEntry* entry = entry_at(entry_address);
            if (entry->active == 0) continue;
            if (listener->owner == entry->owner) continue;
            if (!(listener->mask & (1u << (entry->bit & 31)))) continue;
            if (entry->group != 0xFFFFFFFFu) {   // 0x0006DC9C..0x0006DCC0
                if (listener->group_mode == 0) {
                    if (listener->group == entry->group) continue;
                } else {
                    if (listener->group_mode != 1 || listener->group != entry->group) continue;
                }
            }
            if (entry->flag != 0) best = entry->id;
            // The distance in the horizontal plane must be at least the minimum and at most the maximum of the
            // entry's bit (the table read with no bound: FCOM, FCOMP).
            const float distance = math::horizontal_distance(&entry->position, &listener->position);
            if (!(distance >= listener->minimum_distance)) continue;
            float maximum;
            std::memcpy(&maximum, reinterpret_cast<const uint8_t*>(&listener->maximum_distance[0]) + size_t(entry->bit) * 4,
                        sizeof maximum);
            if (!(distance <= maximum)) continue;
            // The height difference (53-bit): above -height_below and below height_above.
            const double dy = double(entry->position.y) - double(listener->position.y);
            if (!(dy > -double(listener->height_below))) continue;
            if (!(dy < double(listener->height_above))) continue;
            // The direction to the entry in the horizontal plane against the listener's facing.
            Vector3 toward;
            math::subtract(&toward, &entry->position, &listener->position);
            toward.y = 0.0f;
            math::normalize(&toward, &toward);
            if (!(math::dot(&toward, &listener->direction) >= double(cosine_of_half))) continue;
            if (listener->chooses_by_id != 0) {
                if (listener->chosen != entry->id) continue;
                best = entry->id;
                if (entry->first_count >= kEntryTargets) continue;
                entry->first_values[entry->first_count] = listener->value;
                ++entry->first_count;
                continue;
            }
            // The nearest to the listener's line wins; the entry chosen last time gets 10 units of advantage.
            Vector3 closest;
            float line_distance = math::closest_on_line(&closest, &entry->position, &line);
            if (entry->id == listener->chosen) {
                const double advantaged = double(line_distance) - 10.0;   // FSUB [0x001CA81C]
                line_distance = float(advantaged);                       // FST DWORD
                if (advantaged < 0.0) line_distance = 0.0f;
            }
            const float along = math::distance(&listener->position, &closest);
            if (!(line_distance < best_line_distance)) continue;
            // Within one unit of the best so far, the nearer along the line wins (|difference| through 0x0014C7F0).
            const float difference = float(double(line_distance) - double(best_line_distance));
            if (math::absolute(difference) < 1.0f && !(along < best_along)) continue;
            best = entry->id;
            best_line_distance = line_distance;
            best_along = along;
        }
        // 0x0006DE4D..0x0006DE8D: the entry chosen by distance gets the listener's value in its second list.
        if (best != 0xFFFFFFFFu && listener->chooses_by_id == 0) {
            const GuestAddr found = locate(self, best);
            if (found != 0 && entry_at(found)->second_count < kEntryTargets) {
                entry_at(found)->second_values[entry_at(found)->second_count] = listener->value;
                ++entry_at(found)->second_count;
            }
        }
        listener->chosen = best;
    }
}

}  // namespace game::stage
