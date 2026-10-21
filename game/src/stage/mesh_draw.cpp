// The mesh drawing object (mesh_draw.h).
#include "stage/mesh_draw.h"

#include <cstring>

#include "crt/malloc.h"
#include "game/guest.h"
#include "matrix/matrix.h"

namespace game::stage {
namespace {

// Slot `slot` of the device object, called stdcall with the object first.
uint32_t call_device(GuestAddr device, uint32_t slot, std::initializer_list<uint32_t> arguments) {
    uint32_t words[4];
    uint32_t count = 0;
    words[count++] = device;
    for (uint32_t a : arguments) words[count++] = a;
    guest::Call call;
    call.target = guest::virtual_target(device, slot);
    call.convention = guest::Convention::Stdcall;
    call.args = words;
    call.count = count;
    return guest::call(call).eax;
}

// The object's own slot 0x20 (thiscall, the buffer on the stack).
void release_through_slot(MeshDraw* self, uint32_t buffer) {
    const GuestAddr address = xmem::guest(self);
    guest::thiscall(guest::virtual_target(address, 0x20), address, {buffer});
}

// Loads the i-th matrix of the array at *(matrices + 0x20) (64 bytes apart) as the current matrix.
void load_matrix(GuestAddr matrices, uint32_t i) {
    const GuestAddr base = *xmem::host<GuestAddr>(matrices + 0x20);
    matrix::load(xmem::host<matrix::Matrix>(base + i * sizeof(matrix::Matrix)));
}

}  // namespace

// 0x00069A30..0x00069A67.
MeshDraw* construct_mesh_draw(MeshDraw* self) {
    draw::construct_draw_object(reinterpret_cast<draw::DrawObject*>(self));
    self->flags |= 0x1000;
    self->vtable = kMeshDrawVtable;
    self->dword_0x78 = 0x80000000u;
    const uint32_t height = 0x43160000u, half = 0x3F000000u;   // 150.0f and 0.5f, stored as the dwords they are
    std::memcpy(&self->height, &height, 4);
    std::memcpy(&self->half, &half, 4);
    self->dword_0x80 = 1;
    return self;
}

// 0x00069CC0..0x00069D08.
uint32_t release_buffers(MeshDraw* self) {
    if (self->parts != 0) {
        release_through_slot(self, self->parts);
        crt::free(self->parts);
        self->parts = 0;
    }
    if (self->buffer != 0) {
        release_through_slot(self, self->buffer);
        crt::free(self->buffer);
        self->buffer = 0;
    }
    return 0;
}

// 0x00069D10..0x00069D5E.
void submit_part(MeshDraw* self, const uint32_t* source) {
    const uint32_t first = source[0];
    if (first != 0) call_device(self->device, (self->flags & 2) ? 0x14 : 0x10, {first});
    if (source[0x64 / 4] != 0) release_through_slot(self, source[0x64 / 4]);
    if (source[0x68 / 4] != 0) release_through_slot(self, source[0x68 / 4]);
}

// 0x00069D70..0x00069DB9.
void draw_parts_at_height(MeshDraw* self, uint32_t /*unused*/, GuestAddr matrices) {
    GuestAddr part = self->parts;
    for (uint32_t i = 0; i < self->part_count; ++i, part += kMeshPartBytes) {
        const uint32_t first = *xmem::host<uint32_t>(part);
        if (first == 0) continue;
        load_matrix(matrices, i);
        uint32_t height;
        std::memcpy(&height, &self->height, 4);   // [ESI+0x74], pushed as a dword
        call_device(self->device, 0x14, {first, height});
    }
}

// 0x00069DC0..0x00069E05.
void draw_parts(MeshDraw* self, uint32_t /*unused*/, GuestAddr matrices) {
    GuestAddr part = self->parts;
    for (uint32_t i = 0; i < self->part_count; ++i, part += kMeshPartBytes) {
        const uint32_t first = *xmem::host<uint32_t>(part);
        if (first == 0) continue;
        load_matrix(matrices, i);
        call_device(self->device, 0x1C, {first});
    }
}

}  // namespace game::stage
