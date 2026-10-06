// The drawing object's constructor and the volume transform (draw.h): 0x00048100 and 0x0004A750.
#include "draw/draw.h"
#include "matrix/matrix.h"

namespace game::draw {

// MOV EAX,ECX, then 29 dword stores of immediates (ECX = 0, EDX = 0.08 and later 0.5). They touch only the object, so
// their order does not matter; they are written here by offset. +0x14 and +0x1C are left alone. EAX keeps the object.
DrawObject* construct_draw_object(DrawObject* self) {
    self->vtable = kDrawObjectVtable;
    self->target = 0;
    self->dword_0x08 = 0;
    self->dword_0x0C = 0;
    self->dword_0x10 = 0;
    self->dword_0x18 = 0;
    self->dword_0x20 = 0;
    self->flags = 9;
    self->float_0x28 = 0.08f;   // 0x3DA3D70A
    self->dword_0x2C = 0;
    self->dword_0x30 = 0;
    self->float_0x34 = 1.0f;    // 0x3F800000
    self->float_0x38 = 0.08f;
    self->dword_0x3C = 0;
    self->dword_0x40 = 1;
    self->dword_0x44 = 0;
    for (float& half : self->halves) half = 0.5f;   // 0x3F000000, stored +0x54 first and +0x48 last
    self->float_0x58 = -1.0f;   // 0xBF800000
    self->dword_0x5C = 0;
    self->dword_0x60 = 0;
    self->callback_slot40 = kCallbackSlot40;
    self->callback_slot58 = kCallbackSlot58;
    self->dword_0x6C = 0;
    self->dword_0x70 = 0;
    return self;
}

// Six passes (EBP counts down from 6): 0x001BAB20 (ECX = out's point, EDX = in's point), then 0x001BAC00 (ECX = out's
// normal, EDX = in's normal, reached as EBX + ESI with EBX = in - out).
void transform_volume(Volume* out, const Volume* in) {
    for (int i = 0; i < 6; ++i) {
        matrix::transform_point(&out->points[i], &in->points[i]);
        matrix::transform_vector(&out->normals[i], &in->normals[i]);
    }
}

}  // namespace game::draw
