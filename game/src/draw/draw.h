#pragma once
// Drawing objects: the code of one source file at 0x00046xxx-0x0004A7A0 (survey §3.1: a class's methods lie together),
// which uses the matrix stack. It holds:
// - the class with vtable 0x001CAA8C, whose constructor is 0x00048100 and whose slot 0 is 0x0004A6C0. 25 callers
//   allocate 0x74 bytes for one (PUSH 0x74; CALL 0x0004A8F0, malloc, as at 0x0002A3C3); four derived classes'
//   constructors (0x0003D790, 0x00040540, 0x000416C0, 0x00069A30) call it first;
// - after it, the convex volume helpers: 0x0004A750 (here) moves a volume by the current matrix; 0x0004A6F0 (a point
//   in a volume) is another batch's.
//
// What the class draws is not known yet [I], so most fields are named for their offset and the value the constructor
// gives them.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::draw {

constexpr xmem::GuestAddr kDrawObjectVtable = 0x001CAA8C;
// The two functions the constructor stores at +0x64 and +0x68: thunks that call the vtable slots 0x40 and 0x58 of the
// object at +0x04 with their own stack arguments (one and three).
constexpr xmem::GuestAddr kCallbackSlot40 = 0x000476F0;
constexpr xmem::GuestAddr kCallbackSlot58 = 0x00047710;

struct DrawObject {
    xmem::GuestAddr vtable;      // +0x00: 0x001CAA8C
    xmem::GuestAddr target;      // +0x04: the object the callbacks at +0x64/+0x68 call through; 0
    uint32_t dword_0x08;         // 0
    uint32_t dword_0x0C;         // 0
    uint32_t dword_0x10;         // 0
    uint8_t unknown_0x14[4];
    uint32_t dword_0x18;         // 0
    uint8_t unknown_0x1C[4];
    uint32_t dword_0x20;         // 0
    uint32_t flags;              // +0x24: 9; slot 1 (0x00048190) clears bit 0
    float float_0x28;            // 0.08 (0x3DA3D70A)
    uint32_t dword_0x2C;         // 0
    uint32_t dword_0x30;         // 0
    float float_0x34;            // 1.0
    float float_0x38;            // 0.08
    uint32_t dword_0x3C;         // 0
    uint32_t dword_0x40;         // 1
    uint32_t dword_0x44;         // 0
    float halves[4];             // +0x48..+0x54: 0.5 each
    float float_0x58;            // -1.0
    uint32_t dword_0x5C;         // 0
    uint32_t dword_0x60;         // 0
    xmem::GuestAddr callback_slot40;   // +0x64: 0x000476F0
    xmem::GuestAddr callback_slot58;   // +0x68: 0x00047710
    uint32_t dword_0x6C;         // 0
    uint32_t dword_0x70;         // 0
};
static_assert(offsetof(DrawObject, target) == 0x04 && offsetof(DrawObject, dword_0x10) == 0x10 &&
                  offsetof(DrawObject, dword_0x18) == 0x18 && offsetof(DrawObject, dword_0x20) == 0x20 &&
                  offsetof(DrawObject, flags) == 0x24 && offsetof(DrawObject, float_0x28) == 0x28 &&
                  offsetof(DrawObject, float_0x34) == 0x34 && offsetof(DrawObject, dword_0x40) == 0x40 &&
                  offsetof(DrawObject, halves) == 0x48 && offsetof(DrawObject, float_0x58) == 0x58 &&
                  offsetof(DrawObject, callback_slot40) == 0x64 && offsetof(DrawObject, callback_slot58) == 0x68 &&
                  offsetof(DrawObject, dword_0x70) == 0x70,
              "the fields 0x00048100 writes");
static_assert(sizeof(DrawObject) == 0x74, "the allocation of 25 callers (PUSH 0x74 before 0x0004A8F0, malloc)");

// A convex volume: six planes, each a point on it and its normal, the points first (0x0004A750 transforms the six
// points, then the six normals at +0x48).
struct Volume {
    Vector3 points[6];
    Vector3 normals[6];
};
static_assert(offsetof(Volume, normals) == 0x48 && sizeof(Volume) == 0x90, "six points, then six normals at +0x48");

// 0x00048100, thiscall with no stack arguments (fastcall of the object): the constructor. Returns the object (EAX).
DrawObject* construct_draw_object(DrawObject* self);
// 0x0004A750, cdecl: for each plane, out's point is in's point by the current matrix (0x001BAB20), then out's normal is
// in's normal by its rotation (0x001BAC00).
void transform_volume(Volume* out, const Volume* in);

}  // namespace game::draw
