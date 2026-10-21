// The stage's ground geometry (ground.h): the volume-set list and the ground world.
#include "stage/ground.h"

#include <cstring>

#include "crt/malloc.h"
#include "draw/draw.h"
#include "media/media.h"

namespace game::stage {
namespace {

template <typename T>
T* at(GuestAddr address) {
    return xmem::host<T>(address);
}

// A segment crosses a triangle: it meets the triangle's plane (0x0014C100, which writes the point), the point is between
// the segment's ends (0x0014B800) and inside the triangle (0x0014BCB0). The same three calls, in this order, are made
// by 0x00066110, 0x00066D80 and 0x0006F8C0.
bool segment_crosses(const math::Segment* segment, const math::Triangle* triangle) {
    Vector3 point;
    return math::line_meets_plane(&point, segment, triangle) != 0 && math::between_ends(segment, &point) != 0 &&
           math::point_in_triangle(triangle, &point) != 0;
}

}  // namespace

// --- VolumeSetList ---

// 0x00066990..0x000669F9. PUSH 0x18; CALL 0x0004A8F0 (the jump thunk to the CRT's malloc).
GuestAddr append_volume_set(VolumeSetList* self, const VolumeSetSource* source) {
    const GuestAddr node_address = crt::malloc(sizeof(VolumeSet));
    // The volumes are copied in 0x90-byte units: count * 9 * 16 (LEA ECX,[ECX+ECX*8]; SHL ECX,4); REP MOVSD, then MOVSB.
    const uint32_t bytes = source->count * sizeof(draw::Volume);
    const GuestAddr volumes = crt::malloc(bytes);
    at<VolumeSet>(node_address)->volumes = volumes;
    std::memcpy(at<uint8_t>(volumes), at<uint8_t>(source->volumes), bytes);
    VolumeSet* node = at<VolumeSet>(node_address);
    node->count = source->count;
    node->next = 0;
    // Appended at the tail: the tail link gets the node, the node remembers the link, the tail becomes the node's next.
    *at<GuestAddr>(self->set_tail_link) = node_address;
    node->prev_link = self->set_tail_link;
    self->set_tail_link = node_address + offsetof(VolumeSet, next);
    return node_address;
}

// 0x00066A00..0x00066A3B.
void remove_volume_set(VolumeSetList* self, GuestAddr set_address) {
    VolumeSet* set = at<VolumeSet>(set_address);
    *at<GuestAddr>(set->prev_link) = set->next;   // MOV [EAX],EDX
    if (set->next != 0) {
        at<VolumeSet>(set->next)->prev_link = set->prev_link;
    } else {
        self->set_tail_link = set->prev_link;   // [ECX+8]: ECX is still the list
    }
    if (set->volumes != 0) crt::free(set->volumes);
    crt::free(set_address);
}

// 0x00066A40..0x00066A65.
GuestAddr append_point(VolumeSetList* self) {
    const GuestAddr node_address = crt::malloc(sizeof(SetPoint));
    SetPoint* node = at<SetPoint>(node_address);
    node->next = 0;
    *at<GuestAddr>(self->point_tail_link) = node_address;
    node->prev_link = self->point_tail_link;
    self->point_tail_link = node_address + offsetof(SetPoint, next);
    return node_address;
}

// 0x00066A70..0x00066AA2.
void remove_point(VolumeSetList* self, GuestAddr point_address) {
    SetPoint* point = at<SetPoint>(point_address);
    *at<GuestAddr>(point->prev_link) = point->next;
    if (point->next != 0) {
        at<SetPoint>(point->next)->prev_link = point->prev_link;
    } else {
        self->point_tail_link = point->prev_link;
    }
    crt::free(point_address);
}

// 0x00066AD0..0x00066B7F.
void assign_points_to_sets(VolumeSetList* self) {
    self->pair_count = 0;
    for (GuestAddr set_address = self->first_set; set_address != 0; set_address = at<VolumeSet>(set_address)->next) {
        VolumeSet* set = at<VolumeSet>(set_address);
        set->pairs = self->pairs + self->pair_count * 8;   // LEA EAX,[EDX+EAX*8]
        set->pair_count = 0;
        for (GuestAddr point_address = self->first_point; point_address != 0;
             point_address = at<SetPoint>(point_address)->next) {
            const SetPoint* point = at<SetPoint>(point_address);
            // The point is inside one of the set's volumes (each tested with 0x0004A6F0, in order).
            const draw::Volume* volumes = at<draw::Volume>(set->volumes);
            uint32_t found = 0;
            while (found < set->count && media::point_in_volume(&point->position, &volumes[found]) == 0) ++found;
            if (found >= set->count) continue;   // CMP EDI,[ESI+4]; JAE
            uint32_t* pair = at<uint32_t>(set->pairs + set->pair_count * 8);
            pair[0] = point->value_a;
            pair[1] = point->value_b;
            ++set->pair_count;
            ++self->pair_count;
        }
    }
}

// 0x00066B80..0x00066BAC.
VolumeSetList* destroy_volume_set_list(VolumeSetList* self, uint32_t flags) {
    const GuestAddr pairs = self->pairs;
    self->vtable = kVolumeSetListVtable;
    if (pairs != 0) crt::free(pairs);
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

// --- GroundWorld ---

// 0x00066BB0..0x00066CA0.
GuestAddr append_ground_set(GroundWorld* self, const GroundSource* source, uint32_t arg) {
    const GuestAddr node_address = crt::malloc(sizeof(GroundSet));
    const GuestAddr records = crt::malloc(source->count * sizeof(GroundRecord));   // IMUL EAX,EAX,0x6C
    at<GroundSet>(node_address)->records = records;
    for (uint32_t i = 0; i < source->count; ++i) {   // the count is read again after each quad
        // 0x00066BF0..0x00066C4C: the quad's corners are v0 (+0), v1 (+0xC), v2 (+0x18), v3 (+0x24).
        Vector3* quad = at<Vector3>(source->quads + i * kGroundQuadBytes);
        GroundRecord* record = at<GroundRecord>(records + i * sizeof(GroundRecord));
        math::make_triangle_with_vertices(&record->first, &quad[0], &quad[3], &quad[2]);
        math::make_triangle_with_vertices(&record->second, &quad[0], &quad[2], &quad[1]);
        std::memcpy(record->vector, &quad[4], sizeof record->vector);   // the 12 bytes at +0x30
    }
    GroundSet* node = at<GroundSet>(node_address);
    node->count = source->count;
    node->arg = arg;
    node->next = 0;
    // (0x00066C7A..0x00066C88 walks the list from its first set to the end when arg and the first set are not 0, and
    // uses nothing it reads.)
    *at<GuestAddr>(self->set_tail_link) = node_address;
    node->prev_link = self->set_tail_link;
    self->set_tail_link = node_address + offsetof(GroundSet, next);
    return node_address;
}

// 0x00066CB0..0x00066CF7.
void remove_ground_set(GroundWorld* self, GuestAddr set_address) {
    GroundSet* set = at<GroundSet>(set_address);
    crt::free(set->records);
    *at<GuestAddr>(set->prev_link) = set->next;
    if (set->next != 0) {
        at<GroundSet>(set->next)->prev_link = set->prev_link;
    } else {
        self->set_tail_link = set->prev_link;
    }
    crt::free(set_address);
}

// 0x00066D00..0x00066D33.
GuestAddr append_probe(GroundWorld* self, uint32_t mode) {
    const GuestAddr node_address = crt::malloc(sizeof(GroundProbe));
    GroundProbe* node = at<GroundProbe>(node_address);
    node->mode = mode;
    node->index = 0;
    node->distance = 0;
    node->laps = 0;
    node->next = 0;
    *at<GuestAddr>(self->probe_tail_link) = node_address;
    node->prev_link = self->probe_tail_link;
    self->probe_tail_link = node_address + offsetof(GroundProbe, next);
    return node_address;
}

// 0x00066D40..0x00066D72.
void remove_probe(GroundWorld* self, GuestAddr probe_address) {
    GroundProbe* probe = at<GroundProbe>(probe_address);
    *at<GuestAddr>(probe->prev_link) = probe->next;
    if (probe->next != 0) {
        at<GroundProbe>(probe->next)->prev_link = probe->prev_link;
    } else {
        self->probe_tail_link = probe->prev_link;
    }
    crt::free(probe_address);
}

// 0x00066FF0..0x0006700C.
uint32_t first_marked_set_count(const GroundWorld* self) {
    for (GuestAddr set = self->first_set; set != 0; set = at<GroundSet>(set)->next) {
        if (at<GroundSet>(set)->arg != 0) return at<GroundSet>(set)->count;
    }
    return 0xFFFFFFFFu;   // OR EAX,-1
}

// 0x00067010..0x0006702C.
GroundWorld* destroy_ground_world(GroundWorld* self, uint32_t flags) {
    self->vtable = kGroundWorldVtable;
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

namespace {

// The second pass for one probe against one set (0x00066EA0..0x00066FC8): the probe's index is moved through the set's
// records by a small state machine until neither neighbour is crossed. `again` and `second` are the originals'
// [ESP+0x14] and [ESP+0x10]; `step` is EBX.
void track_set(GroundProbe* probe, const GroundSet* set) {
    const GroundRecord* records = at<GroundRecord>(set->records);
    uint32_t again = 0, second = 0, step = 0;
    for (;;) {
        // 0x00066EB3..0x00066ED3: after the first move, only one of the two neighbours is tried at a time: step 0 when
        // `second` is set, step 1 when it is not.
        bool try_it = true;
        if (again != 0) try_it = (step == 0) != (second == 0);
        bool crossed = false;
        if (try_it) {
            // 0x00066ED3..0x00066F4A: the record `step * 2` before the probe's index, wrapping to the last one.
            int32_t index = probe->index - int32_t(step + step);
            if (index < 0) index = int32_t(set->count) - 1;   // JNS; MOV EAX,[EBP+4]; DEC EAX
            const GroundRecord* record = &records[index];
            crossed = segment_crosses(&probe->segment, &record->first) || segment_crosses(&probe->segment, &record->second);
        }
        if (crossed) {
            // 0x00066F5A..0x00066FAF
            if (step == 0) {
                // The record at the index was crossed: move on to the next, wrapping and counting a lap, and try again
                // from step 0 with both flags set.
                ++probe->index;
                if (!(probe->index < int32_t(set->count))) {
                    ++probe->laps;
                    probe->index = 0;
                }
                again = 1;
                second = 1;
                step = 0;
                continue;
            }
            // Step 1 (the record two before): move back one, wrapping and counting a lap back, and try again from step 0
            // with `again` set and `second` cleared.
            --probe->index;
            if (probe->index < 0) {
                probe->index = int32_t(set->count) - 1;
                --probe->laps;
            }
            again = 1;
            second = 0;
            step = 0;
            continue;
        }
        if (++step < 2) continue;   // 0x00066F4C: INC EBX; CMP EBX,2; JB
        break;
    }
    // 0x00066FAF..0x00066FC5: neither neighbour was crossed: the distance from the probe's end to the plane of the first
    // triangle of the record at the index (0x0014BD00, whose projected point is not wanted: ECX 0).
    probe->distance = math::distance_to_plane(nullptr, &probe->segment.end, &records[probe->index].first);
}

}  // namespace

// 0x00066D80..0x00066FE5.
void update_probes(GroundWorld* self) {
    for (GuestAddr probe_address = self->first_probe; probe_address != 0; probe_address = at<GroundProbe>(probe_address)->next) {
        GroundProbe* probe = at<GroundProbe>(probe_address);
        probe->hit = 0;
        // 0x00066DA3..0x00066E86: the first record, over all the sets in order, one of whose triangles the segment crosses.
        bool found = false;
        for (GuestAddr set_address = self->first_set; set_address != 0 && !found; set_address = at<GroundSet>(set_address)->next) {
            const GroundSet* set = at<GroundSet>(set_address);
            const GroundRecord* records = at<GroundRecord>(set->records);
            for (uint32_t i = 0; i < set->count && !found; ++i) {
                const math::Triangle* hit = nullptr;
                if (segment_crosses(&probe->segment, &records[i].first)) hit = &records[i].first;
                else if (segment_crosses(&probe->segment, &records[i].second)) hit = &records[i].second;
                if (hit == nullptr) continue;
                probe->hit = 1;
                std::memcpy(probe->normal, &hit->normal, sizeof probe->normal);   // three dwords, as MOV copies them
                found = true;
            }
        }
        // 0x00066E88..0x00066FC8: a probe with a mode tracks its record in each marked set.
        if (probe->mode == 0) continue;
        for (GuestAddr set_address = self->first_set; set_address != 0; set_address = at<GroundSet>(set_address)->next) {
            const GroundSet* set = at<GroundSet>(set_address);
            if (set->arg == 0) continue;
            track_set(probe, set);
        }
    }
}

}  // namespace game::stage
