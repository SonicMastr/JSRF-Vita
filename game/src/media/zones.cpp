// The zone list at 0x001EFC74 (vtable 0x001CA168): add_zone 0x00039920, remove_zone 0x000399C0, add_probe 0x00039A10,
// update_probes 0x00039A80 and the deleting destructor 0x00039B30. Its two lists keep, for each node, the address of
// the link that points at it, and for the list, the address of the last link, so appending and unlinking need no walk.
// The probes' unlink is the folded 0x00039A40 (game/src/common/event_folded.cpp).
#include <cstddef>

#include "crt/malloc.h"
#include "game/global.h"
#include "media/media.h"

namespace game::media {

// 0x00039920. REP MOVSD copies the volume (0x24 dwords); then the settings come from the source's +0x90, +0xA0, +0xA4,
// +0xA8, the eight dwords from +0xAC, and +0x94, in that order. The zone and the source are separate blocks, so the
// order of the stores does not show. The zone goes after the last link: next = 0, *tail = zone, link = tail,
// tail = &next.
xmem::GuestAddr add_zone(ZoneList* self, const ZoneSource* source) {
    const xmem::GuestAddr address = crt::malloc(uint32_t(sizeof(Zone)));
    Zone& zone = global<Zone>(address);
    zone.volume = source->volume;
    zone.settings.a = source->a;
    for (int i = 0; i < 3; ++i) zone.settings.b[i] = source->b[i];
    for (int i = 0; i < 8; ++i) zone.settings.c[i] = source->c[i];
    zone.settings.d = source->d;
    zone.next = 0;
    global<xmem::GuestAddr>(self->zones_tail) = address;
    zone.link = self->zones_tail;
    self->zones_tail = address + uint32_t(offsetof(Zone, next));
    return address;
}

// 0x000399C0: *link = next; then either the next zone takes the link, or (the zone was the last) the tail goes back to
// it. The zone is freed last (0x0004A900, the _free thunk).
void remove_zone(ZoneList* self, xmem::GuestAddr address) {
    Zone& zone = global<Zone>(address);
    global<xmem::GuestAddr>(zone.link) = zone.next;
    if (zone.next != 0) global<Zone>(zone.next).link = zone.link;
    else self->zones_tail = zone.link;
    crt::free(address);
}

// 0x00039A10: malloc(0x4C) with only next cleared, appended as add_zone appends.
xmem::GuestAddr add_probe(ZoneList* self) {
    const xmem::GuestAddr address = crt::malloc(uint32_t(sizeof(Probe)));
    Probe& probe = global<Probe>(address);
    probe.next = 0;
    global<xmem::GuestAddr>(self->probes_tail) = address;
    probe.link = self->probes_tail;
    self->probes_tail = address + uint32_t(offsetof(Probe, next));
    return address;
}

// 0x00039A80. For each probe: inside = 0, then the zones from the head until one holds the probe's position
// (0x0004A6F0), whose settings the probe takes with inside = 1. The original also leaves the zone loop when inside is
// non-zero after a miss (0x00039ABE); nothing between the store of 0 and that test writes it, but the test is kept.
// The settings are copied in the original's order (+0x90, the three from +0x94, the eight from +0xA0, +0xC0); the zone
// and the probe are separate blocks.
void update_probes(ZoneList* self) {
    for (xmem::GuestAddr p = self->probes; p != 0; p = global<Probe>(p).next) {
        Probe& probe = global<Probe>(p);
        probe.inside = 0;
        for (xmem::GuestAddr z = self->zones; z != 0; z = global<Zone>(z).next) {
            const Zone& zone = global<Zone>(z);
            if (point_in_volume(&probe.position, &zone.volume) != 0) {
                probe.inside = 1;
                probe.settings = zone.settings;
                break;
            }
            if (probe.inside != 0) break;
        }
    }
}

// 0x00039B30: the scalar deleting destructor. TEST byte ptr [ESP+4],1 reads only bit 0 of the flags.
xmem::GuestAddr destroy_zone_list(ZoneList* self, uint32_t flags) {
    self->vtable = kZoneListVtable;
    const xmem::GuestAddr address = xmem::guest(self);
    if ((flags & 1) != 0) crt::free(address);
    return address;
}

}  // namespace game::media
