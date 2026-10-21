#pragma once
// The scene object (vtable 0x001CB0A0, deleting destructor 0x000663C0): a class of the stage file that keeps a list of
// sets of ground records (0x1D8 bytes each), a list of items, a table of 32 slots, and draws an overlay. What it is for
// is known only from the code [I]. Fields no function here touches are padding.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "draw/draw.h"
#include "math/math.h"
#include "vector3.h"

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kSceneObjectVtable = 0x001CB0A0;

// A record of a set: a kind, four triangles (0x30 apart from +8), a table of 32 slots, and a volume.
struct SceneRecord {
    uint32_t kind;                // +0x00: 0 (four triangles), 1 or 2 (the volume); other kinds are skipped
    uint8_t unknown_0x04[4];
    math::Triangle triangle_a;    // +0x08 (its normal at +0x18)
    uint8_t unknown_0x30[8];
    math::Triangle triangle_b;    // +0x38
    uint8_t unknown_0x60[8];
    math::Triangle triangle_c;    // +0x68 (its normal at +0x78)
    uint8_t unknown_0x90[8];
    math::Triangle triangle_d;    // +0x98
    uint8_t unknown_0xC0[8];
    uint32_t slots[32];           // +0xC8: the item value (or -1) for each item id
    draw::Volume volume;          // +0x148
};
static_assert(offsetof(SceneRecord, triangle_a) == 0x08 && offsetof(SceneRecord, triangle_b) == 0x38 &&
                  offsetof(SceneRecord, triangle_c) == 0x68 && offsetof(SceneRecord, triangle_d) == 0x98 &&
                  offsetof(SceneRecord, slots) == 0xC8 && offsetof(SceneRecord, volume) == 0x148 &&
                  sizeof(SceneRecord) == 0x1D8,
              "0x00066110 steps the records by 0x1D8 and reads these fields");

// A set of records: an id (an item of the same id skips it), the records, and the next set.
struct SceneSet {
    uint32_t id;                  // +0x00
    uint8_t unknown_0x04[4];
    GuestAddr records;            // +0x08
    uint32_t count;               // +0x0C
    uint8_t unknown_0x10[4];
    GuestAddr next;               // +0x14
};
static_assert(offsetof(SceneSet, records) == 8 && offsetof(SceneSet, count) == 0x0C && offsetof(SceneSet, next) == 0x14,
              "0x00066110");

// An item: an id and a value, a point, and a segment (its direction at +0x24 is what the triangles' normals are tested against).
struct SceneItem {
    uint32_t id;                  // +0x00: the slot of the object's table the value goes into
    uint32_t value;               // +0x04
    Vector3 point;                // +0x08
    math::Segment segment;        // +0x14
    uint8_t unknown_0x40[8];
    GuestAddr next;               // +0x48
};
static_assert(offsetof(SceneItem, segment) == 0x14 && offsetof(SceneItem, next) == 0x48, "0x00066110");

struct SceneObject {
    GuestAddr vtable;             // +0x00: 0x001CB0A0
    GuestAddr sets;               // +0x04: the first SceneSet
    uint8_t unknown_0x08[4];
    GuestAddr items;              // +0x0C: the first SceneItem
    uint8_t unknown_0x10[4];
    uint32_t slot_table[32];      // +0x14: -1, or the value of the item with that id
    uint8_t unknown_0x94[4];
    uint32_t state;               // +0x98: 1 lets 0x00066550 draw
    uint8_t unknown_0x9C[8];
    uint32_t flags;               // +0xA4: bit 1 stops both overlay draws, bit 3 lets 0x00066660 draw
    uint8_t unknown_0xA8[0x0C];
    GuestAddr overlay;            // +0xB4: an object whose first two dwords are the objects to draw
    uint32_t overlay_arg_b8;      // +0xB8
    uint32_t overlay_arg_bc;      // +0xBC
};
static_assert(offsetof(SceneObject, slot_table) == 0x14 && offsetof(SceneObject, state) == 0x98 &&
                  offsetof(SceneObject, flags) == 0xA4 && offsetof(SceneObject, overlay) == 0xB4 &&
                  offsetof(SceneObject, overlay_arg_bc) == 0xBC,
              "0x00066110, 0x00066550, 0x00066660");

// The vectors the two overlays are moved by (matrix::translate_by), 12 bytes each in the XBE's data.
constexpr GuestAddr kOverlayOffsetA = 0x001FB8B4, kOverlayOffsetB = 0x001FB8C0;

// 0x000663C0 (thiscall, RET 4): the deleting destructor: stores the vtable and, when bit 0 of `flags` is set, frees it.
SceneObject* destroy_scene_object(SceneObject* self, uint32_t flags);
// 0x00066110 (thiscall, no argument): sets the slot table to -1, then for each item stores its value at its id and, for
// each record of every set but those with the item's id, sets the item's slot of that record: the item's value when its
// segment crosses a triangle the right way round (kind 0), when its point is inside the volume (kinds 1 and 2), else -1.
void update_scene_slots(SceneObject* self);
// 0x00066550 (thiscall, RET 4; the argument is never read): when state is 1 and flags bit 1 is clear, draws the overlay
// moved by kOverlayOffsetA. Lockstep-only (every call is virtual).
void draw_overlay_a(SceneObject* self, uint32_t unused);
// 0x00066660 (thiscall, RET 4): the same when flags bit 3 is set and bit 1 clear, moved by kOverlayOffsetB.
void draw_overlay_b(SceneObject* self, uint32_t unused);

}  // namespace game::stage
