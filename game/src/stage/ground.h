#pragma once
// The stage's ground geometry (spec M20, plan B4): two list classes of the file at 0x00066xxx, which keep convex volumes
// and triangles in malloc'd nodes and answer where a moving point stands.
//   - VolumeSetList (vtable 0x001CB0F0, deleting destructor 0x00066B80): sets of volumes and a list of points; 0x00066AD0
//     gives each set the (a, b) pairs of the points inside it.
//   - GroundWorld (vtable 0x001CB0F4, deleting destructor 0x00067010): sets of ground quads, turned into two triangles
//     each (0x00066BB0), and a list of probes, line segments that 0x00066D80 tests against the triangles.
// What the lists are for is known only from the code [I]. Every node lives on the game's heap (crt::malloc), so the
// functions that add or remove one are lockstep-only rows.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "math/math.h"
#include "vector3.h"

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kVolumeSetListVtable = 0x001CB0F0;
constexpr GuestAddr kGroundWorldVtable = 0x001CB0F4;

// --- VolumeSetList ---

// A set of volumes (draw::Volume, 0x90 bytes each), 0x18 bytes, made by 0x00066990.
struct VolumeSet {
    GuestAddr volumes;      // +0x00: a copy of the source's count * 0x90 bytes
    uint32_t count;         // +0x04
    GuestAddr prev_link;    // +0x08: the dword that points at this node: the list's first_set, or the previous node's next
    GuestAddr next;         // +0x0C
    GuestAddr pairs;        // +0x10: this set's slice of the list's pair array (0x00066AD0)
    uint32_t pair_count;    // +0x14
};
static_assert(sizeof(VolumeSet) == 0x18 && offsetof(VolumeSet, next) == 0x0C && offsetof(VolumeSet, pairs) == 0x10,
              "0x00066990 allocates 0x18 bytes");
// What 0x00066990 copies a set from: a pointer to the volumes and how many.
struct VolumeSetSource {
    GuestAddr volumes;
    uint32_t count;
};

// A point of the list, 0x1C bytes, made by 0x00066A40; the caller fills the first 0x14 bytes. The Vector3 at +0 is the
// point (0x00066AD0 hands the node itself to the volume test).
struct SetPoint {
    Vector3 position;       // +0x00
    uint32_t value_a;       // +0x0C
    uint32_t value_b;       // +0x10
    GuestAddr prev_link;    // +0x14
    GuestAddr next;         // +0x18
};
static_assert(sizeof(SetPoint) == 0x1C && offsetof(SetPoint, prev_link) == 0x14 && offsetof(SetPoint, next) == 0x18,
              "0x00066A40 allocates 0x1C bytes");

struct VolumeSetList {
    GuestAddr vtable;            // +0x00: 0x001CB0F0
    GuestAddr first_set;         // +0x04
    GuestAddr set_tail_link;     // +0x08: the dword the next set's address goes into
    GuestAddr first_point;       // +0x0C
    GuestAddr point_tail_link;   // +0x10
    GuestAddr pairs;             // +0x14: the array of (value_a, value_b) pairs 0x00066AD0 fills; freed by the destructor
    uint32_t pair_count;         // +0x18
};
static_assert(offsetof(VolumeSetList, first_set) == 4 && offsetof(VolumeSetList, first_point) == 0x0C &&
                  offsetof(VolumeSetList, pairs) == 0x14 && offsetof(VolumeSetList, pair_count) == 0x18,
              "0x00066AD0, 0x00066B80");

// 0x00066990 (thiscall, RET 4): a new set made from a copy of `source`'s volumes, appended. Returns it (EAX).
GuestAddr append_volume_set(VolumeSetList* self, const VolumeSetSource* source);
// 0x00066A00 (thiscall, RET 4): unlinks `set` and frees its volumes and itself.
void remove_volume_set(VolumeSetList* self, GuestAddr set);
// 0x00066A40 (thiscall, no argument): a new point (only its next is set), appended. Returns it.
GuestAddr append_point(VolumeSetList* self);
// 0x00066A70 (thiscall, RET 4): unlinks `point` and frees it.
void remove_point(VolumeSetList* self, GuestAddr point);
// 0x00066AD0 (thiscall, no argument): rebuilds the pair array: every set's slice holds the (value_a, value_b) of each
// point inside one of its volumes, in point order.
void assign_points_to_sets(VolumeSetList* self);
// 0x00066B80 (thiscall, RET 4): the deleting destructor: stores the vtable, frees the pair array and, when bit 0 of
// `flags` is set, the list.
VolumeSetList* destroy_volume_set_list(VolumeSetList* self, uint32_t flags);

// --- GroundWorld ---

// A quad's two triangles, as 0x00066BB0 builds them from the source quad, 0x6C bytes.
struct GroundRecord {
    math::Triangle first;        // +0x00: (v0, v3, v2)
    uint8_t unknown_0x28[8];
    math::Triangle second;       // +0x30: (v0, v2, v1)
    uint8_t unknown_0x58[8];
    float vector[3];             // +0x60: the quad's vector at +0x30
};
static_assert(sizeof(GroundRecord) == 0x6C && offsetof(GroundRecord, second) == 0x30 && offsetof(GroundRecord, vector) == 0x60,
              "0x00066BB0 steps the records by 0x6C");
// What 0x00066BB0 builds a set from: quads of 0x40 bytes, four corners (12 bytes each) then a vector at +0x30.
constexpr uint32_t kGroundQuadBytes = 0x40;
struct GroundSource {
    GuestAddr quads;
    uint32_t count;
};

// A set of records, 0x14 bytes, made by 0x00066BB0.
struct GroundSet {
    GuestAddr records;      // +0x00: count GroundRecords
    uint32_t count;         // +0x04
    uint32_t arg;           // +0x08: 0x00066FF0 and 0x00066D80 use the sets whose arg is not 0
    GuestAddr prev_link;    // +0x0C
    GuestAddr next;         // +0x10
};
static_assert(sizeof(GroundSet) == 0x14, "0x00066BB0 allocates 0x14 bytes");

// A probe: a line segment (math::Segment) the world tests against its triangles, 0x58 bytes, made by 0x00066D00.
struct GroundProbe {
    math::Segment segment;     // +0x00
    uint8_t unknown_0x2C[4];
    uint32_t hit;              // +0x30: 1 when a triangle of the first pass was hit
    float normal[3];           // +0x34: that triangle's normal
    uint32_t mode;             // +0x40: not 0 for the probes that track their triangle (the second pass)
    int32_t index;             // +0x44: the record the second pass is on
    float distance;            // +0x48: the distance from the segment's end to that record's first triangle's plane
    int32_t laps;              // +0x4C
    GuestAddr prev_link;       // +0x50
    GuestAddr next;            // +0x54
};
static_assert(sizeof(GroundProbe) == 0x58 && offsetof(GroundProbe, hit) == 0x30 && offsetof(GroundProbe, mode) == 0x40 &&
                  offsetof(GroundProbe, prev_link) == 0x50 && offsetof(GroundProbe, next) == 0x54,
              "0x00066D00 allocates 0x58 bytes");

struct GroundWorld {
    GuestAddr vtable;            // +0x00: 0x001CB0F4
    GuestAddr first_set;         // +0x04
    GuestAddr set_tail_link;     // +0x08
    GuestAddr first_probe;       // +0x0C
    GuestAddr probe_tail_link;   // +0x10
};
static_assert(offsetof(GroundWorld, first_set) == 4 && offsetof(GroundWorld, first_probe) == 0x0C, "0x00066BB0, 0x00066D00");

// 0x00066BB0 (thiscall, RET 8): a new set made from `source`'s quads, each turned into two triangles, with `arg` stored
// at +8; appended. Returns it.
GuestAddr append_ground_set(GroundWorld* self, const GroundSource* source, uint32_t arg);
// 0x00066CB0 (thiscall, RET 4): unlinks `set` and frees its records and itself.
void remove_ground_set(GroundWorld* self, GuestAddr set);
// 0x00066D00 (thiscall, RET 4): a new probe, appended, with mode = `mode` and index, distance and laps 0 (the rest of
// its 0x58 bytes is as malloc left it). Returns it.
GuestAddr append_probe(GroundWorld* self, uint32_t mode);
// 0x00066D40 (thiscall, RET 4): unlinks `probe` and frees it.
void remove_probe(GroundWorld* self, GuestAddr probe);
// 0x00066FF0 (thiscall, no argument): the record count of the first set whose arg is not 0, or -1 (the whole EAX).
uint32_t first_marked_set_count(const GroundWorld* self);
// 0x00067010 (thiscall, RET 4): the deleting destructor: stores the vtable and, when bit 0 of `flags` is set, frees it.
GroundWorld* destroy_ground_world(GroundWorld* self, uint32_t flags);
// 0x00066D80 (thiscall, no argument): for each probe, the first record of any set whose first or second triangle the
// probe's segment crosses sets hit and normal; then, for a probe with a mode, each marked set's records are searched
// from the probe's index outward, moving the index (and laps) while they are crossed, and the distance is the probe
// end's from the plane of the record it stops on.
void update_probes(GroundWorld* self);

}  // namespace game::stage
