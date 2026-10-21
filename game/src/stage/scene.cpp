// The scene object (scene.h): its slot update, the deleting destructor and the two overlay draws.
#include "stage/scene.h"

#include <cstring>

#include "crt/malloc.h"
#include "game/global.h"
#include "game/guest.h"
#include "media/media.h"
#include "matrix/matrix.h"
#include "stage/device_state.h"

namespace game::stage {
namespace {

// A segment crosses a triangle (see ground.cpp): the plane (0x0014C100), the ends (0x0014B800), the triangle (0x0014BCB0).
bool segment_crosses(const math::Segment* segment, const math::Triangle* triangle) {
    Vector3 point;
    return math::line_meets_plane(&point, segment, triangle) != 0 && math::between_ends(segment, &point) != 0 &&
           math::point_in_triangle(triangle, &point) != 0;
}

// The slot of the item's id in a record (or in the object's table): a dword at base + id * 4 with no bound on the id.
uint32_t& slot_of(uint32_t* base, uint32_t id) {
    return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(base) + size_t(id) * 4);
}

// The two overlay draws are one routine in two places (0x00066550, 0x00066660): the device's slot 0x84 is given -22.5f,
// the matrix is reset, slot 0x7C gets (0x222, 1000.0f, 1300.0f), the matrix is moved by `offset`, the overlay's first
// object is drawn with the two arguments at +0xB8/+0xBC and its second with two zeros, and slot 0x84 is given 0 again.
// Every call but the matrix's is a virtual one.
void draw_overlay(SceneObject* self, GuestAddr offset) {
    constexpr uint32_t kMinus22Point5 = 0xC1B40000u, k1000 = 0x447A0000u, k1300 = 0x44A28000u;   // float bits
    GuestAddr device = device_wrapper();
    guest::call_stdcall(guest::virtual_target(device, 0x84), {device, kMinus22Point5});
    matrix::load_identity();
    device = device_wrapper();
    guest::call_stdcall(guest::virtual_target(device, 0x7C), {device, 0x222, k1000, k1300});
    matrix::translate_by(&global<Vector3>(offset));
    const GuestAddr first = *xmem::host<GuestAddr>(self->overlay);   // the overlay's first dword
    guest::thiscall(guest::virtual_target(first, 0x14), first, {self->overlay_arg_b8, self->overlay_arg_bc});
    const GuestAddr second = *xmem::host<GuestAddr>(self->overlay + 4);
    guest::thiscall(guest::virtual_target(second, 0x14), second, {0, 0});
    device = device_wrapper();
    guest::call_stdcall(guest::virtual_target(device, 0x84), {device, 0});
}

}  // namespace

// 0x000663C0..0x000663DC.
SceneObject* destroy_scene_object(SceneObject* self, uint32_t flags) {
    self->vtable = kSceneObjectVtable;
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

// 0x00066110..0x000663B2.
void update_scene_slots(SceneObject* self) {
    std::memset(self->slot_table, 0xFF, sizeof self->slot_table);   // 0x00066119: REP STOSD, 32 dwords of -1
    for (GuestAddr item_address = self->items; item_address != 0; item_address = xmem::host<SceneItem>(item_address)->next) {
        SceneItem* item = xmem::host<SceneItem>(item_address);
        slot_of(self->slot_table, item->id) = item->value;   // MOV [EDX+ECX*4+0x14],ESI
        for (GuestAddr set_address = self->sets; set_address != 0; set_address = xmem::host<SceneSet>(set_address)->next) {
            const SceneSet* set = xmem::host<SceneSet>(set_address);
            if (item->id == set->id) continue;   // CMP ECX,[EBX]; JE
            for (uint32_t i = 0; i < set->count; ++i) {
                SceneRecord* record = xmem::host<SceneRecord>(set->records) + i;
                if (record->kind == 0) {
                    // 0x000661C9..0x00066365: the four triangles in turn. The first two give the item's value when the
                    // item's direction and the normal at +0x18 point against each other (dot < 0), else -1; the other
                    // two use the normal at +0x78 the other way round.
                    const Vector3* direction = &item->segment.direction;
                    uint32_t& slot = slot_of(record->slots, item->id);
                    const Vector3* normal_ab = &record->triangle_a.normal;
                    const Vector3* normal_cd = &record->triangle_c.normal;
                    if (segment_crosses(&item->segment, &record->triangle_a))
                        slot = math::dot(direction, normal_ab) < 0.0 ? item->value : 0xFFFFFFFFu;
                    if (segment_crosses(&item->segment, &record->triangle_b))
                        slot = math::dot(direction, normal_ab) < 0.0 ? item->value : 0xFFFFFFFFu;
                    if (segment_crosses(&item->segment, &record->triangle_c))
                        slot = math::dot(direction, normal_cd) < 0.0 ? 0xFFFFFFFFu : item->value;
                    if (segment_crosses(&item->segment, &record->triangle_d))
                        slot = math::dot(direction, normal_cd) < 0.0 ? 0xFFFFFFFFu : item->value;
                } else if (record->kind <= 2) {
                    // 0x0006618F..0x000661C4: kinds 1 and 2: the item's point in the record's volume (0x0004A6F0).
                    slot_of(record->slots, item->id) =
                        media::point_in_volume(&item->point, &record->volume) != 0 ? item->value : 0xFFFFFFFFu;
                }
            }
        }
    }
}

// 0x00066550..0x000665E3.
void draw_overlay_a(SceneObject* self, uint32_t /*unused*/) {
    if (self->state == 1 && !(self->flags & 2)) draw_overlay(self, kOverlayOffsetA);
}

// 0x00066660..0x000666EB.
void draw_overlay_b(SceneObject* self, uint32_t /*unused*/) {
    if ((self->flags & 8) && !(self->flags & 2)) draw_overlay(self, kOverlayOffsetB);
}

}  // namespace game::stage
