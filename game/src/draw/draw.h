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
//
// Since plan M18 T6.3 and T6.4 the area also holds three functions of the renderer's source file at
// 0x0014xxxx-0x0015xxxx (gamma.cpp, colour.cpp): the gamma ramp's builder, a method of the object whose vtable is at
// 0x001E1270, and the material table's colour packers.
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

// --- The gamma ramp (gamma.cpp, plan M18 T6.4) ---

// A ramp of the display's gamma, as D3DGAMMARAMP lays it out: 256 bytes for each of red, green and blue.
struct GammaRamp {
    uint8_t red[256];
    uint8_t green[256];
    uint8_t blue[256];
};
static_assert(sizeof(GammaRamp) == 0x300, "three tables of 256 bytes");

// The object whose vtable is at 0x001E1270 (slot 4, 0x00151DB0, copies `saved` back into `ramp`; slot 5 is 0x00151DD0).
struct GammaControl {
    xmem::GuestAddr vtable;   // +0x000
    GammaRamp ramp;           // +0x004: the ramp 0x00151DD0 builds (red +0x004, green +0x104, blue +0x204)
    GammaRamp saved;          // +0x304: 0x00151DB0 copies it into `ramp`
};
static_assert(offsetof(GammaControl, ramp) == 0x004 && offsetof(GammaControl, saved) == 0x304,
              "the tables 0x00151DD0 and 0x00151DB0 address");

// The channels argument of build_gamma_ramp: which table the ramp goes into (4: all three; anything else: none).
constexpr uint32_t kGammaRed = 1, kGammaGreen = 2, kGammaBlue = 3, kGammaAll = 4;
// E_INVALIDARG, which build_gamma_ramp returns for a contrast or brightness outside [-1, 1] or NaN.
constexpr uint32_t kInvalidArgument = 0x80070057;

// 0x00151DD0, stdcall (RET 0x10; the vtable slot 0x001E1284, `self` the first stack argument): builds a 256-entry ramp
// from `contrast` and `brightness` (each in [-1, 1]) and copies it into the tables `channels` names. Returns 0, or
// kInvalidArgument with nothing written.
uint32_t build_gamma_ramp(GammaControl* self, float contrast, float brightness, uint32_t channels);

// --- The material table's colours (colour.cpp, plan M18 T6.3) ---

// A colour of four floats, D3DCOLORVALUE's layout.
struct ColourValue {
    float r, g, b, a;
};
static_assert(sizeof(ColourValue) == 16, "four floats");

// A record of the material table whose address is at 0x00264D4C: D3DMATERIAL8's layout (0x44 bytes, which
// 0x00150D90's selector 0x100 copies whole), then 12 bytes 0x00150D90 never reads.
struct MaterialRecord {
    ColourValue diffuse;    // +0x00: packed as ARGB (selector 1)
    ColourValue ambient;    // +0x10: packed as RGB (selector 4)
    ColourValue specular;   // +0x20: packed as RGB (selector 2)
    ColourValue emissive;   // +0x30: packed as RGB (selector 8)
    float power;            // +0x40: copied as a dword (selector 0x10)
    uint8_t unknown_0x44[0x0C];
};
static_assert(offsetof(MaterialRecord, ambient) == 0x10 && offsetof(MaterialRecord, specular) == 0x20 &&
                  offsetof(MaterialRecord, emissive) == 0x30 && offsetof(MaterialRecord, power) == 0x40 &&
                  sizeof(MaterialRecord) == 0x50,
              "0x00150D90 indexes the table by index * 0x50 (LEA ESI,[EAX+EAX*4]; SHL ESI,4)");
constexpr xmem::GuestAddr kMaterialTablePointer = 0x00264D4C;

// What 0x00150D90's selector 0x20 writes: the four colours packed, and the power.
struct PackedMaterial {
    uint32_t diffuse;    // ARGB
    uint32_t specular;   // RGB: the order the original writes them in, specular before ambient
    uint32_t ambient;
    uint32_t emissive;
    float power;
};
static_assert(sizeof(PackedMaterial) == 0x14, "five dwords");

// 0x001560C0, a thiscall that never reads ECX, bound as stdcall (RET 4): the colour's r, g and b, each times 255 and
// rounded (CVTSS2SI), as (r << 16) | (g << 8) | b, with no clamp: a channel out of 0-255 spills into the others' bits.
uint32_t pack_rgb(const ColourValue* colour);
// 0x00156050, the same: (a << 24) | (r << 16) | (g << 8) | b, alpha from the fourth float.
uint32_t pack_argb(const ColourValue* colour);
// 0x00150D90, stdcall (RET 0x10; the vtable slot 0x001E10BC): the record `index` of the material table, one of its
// colours packed into `out` by `selector` (1, 2, 4, 8, 0x10, 0x20: the five of PackedMaterial, 0x100: the record's
// first 0x44 bytes). Returns 0, or kInvalidArgument for another selector, with nothing written. `self` is passed on
// as the packers' ECX (+4), which they never read.
uint32_t get_material_colour(xmem::GuestAddr self, uint32_t index, uint32_t selector, uint32_t* out);

// Spec M20: the renderer's record draw, 0x00159650, slot +0x58 of the class whose vtable is at 0x001E1640 (the
// renderer's source file, 0x00158E30-0x0015E8D0). Stdcall, COM style: `self` is the first stack argument, which it
// never reads (RET 0x10). It calls the render device at [0x00265110] (its slot +0x6C, with 6 and -1), then the object
// the record's first dword names: +0x24, +0x20 with 0, and +0x5C when bit 0 of the record's +0x10 is set (else +0x3C)
// with `a` and `b`, all stdcall with the object first. It returns what the last call leaves in EAX. Every call is a
// virtual one, through game::guest (spec M20-D2).
constexpr xmem::GuestAddr kRenderDevice = 0x00265110;   // the render device's pointer
uint32_t draw_record(xmem::GuestAddr self, xmem::GuestAddr record, uint32_t a, uint32_t b);

}  // namespace game::draw
