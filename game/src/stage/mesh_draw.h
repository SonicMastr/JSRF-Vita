#pragma once
// The drawing object of vtable 0x001CC12C (spec M20, plan B4): a class derived from draw::DrawObject (its constructor
// 0x00048100 runs first) that keeps a device object, an array of 0x6C-byte part records and the matrices to draw them
// with. What it draws is not known yet [I]. Its slot 0x20 releases a buffer (0x00069CC0 calls it for the two it owns).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "draw/draw.h"

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kMeshDrawVtable = 0x001CC12C;

struct MeshDraw {
    GuestAddr vtable;               // +0x00: 0x001CC12C
    GuestAddr device;               // +0x04: the object whose vtable slots draw (draw::DrawObject::target)
    GuestAddr parts;                // +0x08: count records of 0x6C bytes; the first dword of one is what the device draws
    GuestAddr buffer;               // +0x0C: a second buffer, released by 0x00069CC0
    uint8_t unknown_0x10[0x0C];
    uint32_t part_count;            // +0x1C
    uint8_t unknown_0x20[4];
    uint32_t flags;                 // +0x24: draw::DrawObject::flags (bit 1 picks the device slot of 0x00069D10)
    uint8_t unknown_0x28[0x74 - 0x28];
    float height;                   // +0x74: 150.0 after the constructor
    uint32_t dword_0x78;            // 0x80000000
    float half;                     // +0x7C: 0.5
    uint32_t dword_0x80;            // 1
};
static_assert(offsetof(MeshDraw, device) == 4 && offsetof(MeshDraw, parts) == 8 && offsetof(MeshDraw, buffer) == 0x0C &&
                  offsetof(MeshDraw, part_count) == 0x1C && offsetof(MeshDraw, flags) == 0x24 &&
                  offsetof(MeshDraw, height) == 0x74 && offsetof(MeshDraw, dword_0x80) == 0x80 &&
                  offsetof(MeshDraw, flags) == offsetof(draw::DrawObject, flags) &&
                  offsetof(MeshDraw, height) == sizeof(draw::DrawObject),
              "a draw::DrawObject and four more dwords");

// The part records' size.
constexpr uint32_t kMeshPartBytes = 0x6C;

// 0x00069A30 (thiscall, no argument): runs draw::construct_draw_object, sets bit 12 of the flags, the vtable and the four
// fields from +0x74. Returns the object (EAX).
MeshDraw* construct_mesh_draw(MeshDraw* self);
// 0x00069CC0 (thiscall, no argument): for the buffers at +8 and +0xC (when set): calls slot 0x20 of the object with the
// buffer, frees it and clears the field. Returns 0. Lockstep-only (a virtual call and the heap).
uint32_t release_buffers(MeshDraw* self);
// 0x00069D10 (thiscall, RET 4): `parts_source`'s first dword goes to the device's slot 0x14 (flags bit 1 set) or 0x10, when
// not 0; then the object's slot 0x20 releases the dwords at +0x64 and +0x68 of `parts_source` when they are not 0.
void submit_part(MeshDraw* self, const uint32_t* parts_source);
// 0x00069D70 (thiscall, RET 8; the first argument is never read): for each of the part_count parts whose first dword is
// not 0, loads the matrix `matrices[i]` (64 bytes apart from the dword at +0x20 of `matrices`) and gives the device's slot
// 0x14 (the device, the part's first dword, the dword at +0x74).
void draw_parts_at_height(MeshDraw* self, uint32_t unused, GuestAddr matrices);
// 0x00069DC0 (thiscall, RET 8): the same with slot 0x1C and no third argument.
void draw_parts(MeshDraw* self, uint32_t unused, GuestAddr matrices);

}  // namespace game::stage
