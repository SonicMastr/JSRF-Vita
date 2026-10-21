#pragma once
// The particle emitter of the model area (model.h): a task of a derived class that owns an array of particles and fades
// their colour, scale and texture frames over their lives. What it draws is not known [I]; the fields are named for what
// the decompiled functions do with them, and the rest of each structure is padding (AGENTS "Decompiling game code" 3).
// A Definition (0x66C bytes) is the emitter's settings: the live one is at +0x17C, and 0x00060E80 blends two others
// (at +0x7E8 and +0xE54) into it by +0x151C. Offsets in a Definition are the emitter's minus 0x17C: 0x00060A40 and
// 0x00060CB0 read a Definition the caller passes.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "matrix/matrix.h"
#include "task/task.h"
#include "vector3.h"

namespace game::model {

struct Definition {
    uint8_t unknown_0x0000[0x100];
    Vector3 position;                     // +0x100: where the effect is (0x000606C0 sets it; 0x0005FE80 and 0x00061F10 add it)
    Vector3 direction;                    // +0x10C: normalised by 0x00060730 and 0x0005F970
    float blended_floats_a[3];            // +0x118: blended between two definitions by 0x00060E80
    uint8_t unknown_0x0124[0x18];
    float key_values[3][3];               // +0x13C: three keys of three values, by key then component (0x000619D0); 0x00060E80 blends the first two of each key
    uint8_t unknown_0x0160[0xC];
    int32_t colour_keys[3][4];            // +0x16C: three keys of four colour channels (0x000613F0), blended by 0x00060E80
    int32_t component_times[4][3];        // +0x19C: when each key of a component starts and ends (0x000619D0)
    int32_t component_modes[2][3];        // +0x1CC: 0: linear, 1: cosine, 2: sine, for the two spans of a component
    int32_t colour_times[4];              // +0x1E4: the colour keys' times (0x000613F0)
    int32_t colour_modes[2];              // +0x1F4: the colour spans' ease modes (0x000613F0)
    float blended_float_1fc;              // +0x1FC: blended
    uint8_t unknown_0x0200[0x10];
    int32_t blended_int_210;              // +0x210: blended (truncated)
    uint8_t unknown_0x0214[0x4];
    float blended_float_218;              // +0x218: blended
    int32_t blended_int_21c;              // +0x21C: blended (truncated)
    float blended_floats_b[3];            // +0x220: blended
    uint8_t unknown_0x022C[0x4];
    float blended_floats_c[3];            // +0x230: blended
    uint8_t unknown_0x023C[0x8];
    int32_t blended_int_244;              // +0x244: blended (truncated)
    uint8_t unknown_0x0248[0x14];
    int32_t blended_int_25c;              // +0x25C: blended (truncated)
    float blended_float_260;              // +0x260: blended
    uint8_t unknown_0x0264[0x4];
    float blended_float_268;              // +0x268: blended
    uint8_t unknown_0x026C[0x60];
    float blended_float_2cc;              // +0x2CC: blended
    int32_t blended_int_2d0;              // +0x2D0: blended (truncated)
    uint8_t unknown_0x02D4[0x4];
    float blended_float_2d8;              // +0x2D8: blended
    int32_t blended_int_2dc;              // +0x2DC: blended (truncated)
    uint8_t unknown_0x02E0[0x38C];
};
static_assert(offsetof(Definition, position) == 0x100 && offsetof(Definition, direction) == 0x10C && offsetof(Definition, blended_floats_a) == 0x118 &&
                  offsetof(Definition, key_values) == 0x13C && offsetof(Definition, colour_keys) == 0x16C && offsetof(Definition, component_times) == 0x19C &&
                  offsetof(Definition, component_modes) == 0x1CC && offsetof(Definition, colour_times) == 0x1E4 && offsetof(Definition, colour_modes) == 0x1F4 &&
                  offsetof(Definition, blended_float_1fc) == 0x1FC && offsetof(Definition, blended_int_210) == 0x210 && offsetof(Definition, blended_float_218) == 0x218 &&
                  offsetof(Definition, blended_int_21c) == 0x21C && offsetof(Definition, blended_floats_b) == 0x220 && offsetof(Definition, blended_floats_c) == 0x230 &&
                  offsetof(Definition, blended_int_244) == 0x244 && offsetof(Definition, blended_int_25c) == 0x25C && offsetof(Definition, blended_float_260) == 0x260 &&
                  offsetof(Definition, blended_float_268) == 0x268 && offsetof(Definition, blended_float_2cc) == 0x2CC && offsetof(Definition, blended_int_2d0) == 0x2D0 &&
                  offsetof(Definition, blended_float_2d8) == 0x2D8 && offsetof(Definition, blended_int_2dc) == 0x2DC,
              "the fields the decompiled functions use");

struct Particle {
    Vector3 position;                     // +0x00: x, y, z (0x00061F10 reads them)
    uint8_t unknown_0x000C[0x20];
    int32_t life;                         // +0x2C: frames to live; negative: for ever (0x000612D0)
    int32_t age;                          // +0x30: frames lived (0x000612D0 counts it up; 0x000613F0 and 0x000619D0 read it)
};
static_assert(offsetof(Particle, position) == 0x0 && offsetof(Particle, life) == 0x2C && offsetof(Particle, age) == 0x30,
              "the fields the decompiled functions use");

struct Emitter {
    task::Task task;                      // +0x00: the root class
    uint8_t unknown_0x0040[0x48];
    xmem::GuestPtr<float> offsets;        // +0x88: three floats a particle: what 0x000619D0 adds to its values
    uint8_t unknown_0x008C[0xD4];
    float alpha;                          // +0x160: 0x000613F0 scales the colour top byte by it unless it is exactly 1.0
    uint8_t unknown_0x0164[0x18];
    Definition definition;                // +0x17C: the live definition
    Definition blend_from;                // +0x7E8: 0x00060E80 blends these two into `definition`
    Definition blend_to;  // +0xE54
    uint8_t unknown_0x14C0[0x14];
    xmem::GuestPtr<xmem::GuestPtr<Particle>> particles; // +0x14D4: an array of the capacity (+0x3C8) particle pointers; null for a free slot
    uint8_t unknown_0x14D8[0x44];
    float blend_factor;                   // +0x151C: 0: all blend_from, 1: all blend_to
};
static_assert(offsetof(Emitter, task) == 0x0 && offsetof(Emitter, offsets) == 0x88 && offsetof(Emitter, alpha) == 0x160 &&
                  offsetof(Emitter, definition) == 0x17C && offsetof(Emitter, blend_from) == 0x7E8 && offsetof(Emitter, blend_to) == 0xE54 &&
                  offsetof(Emitter, particles) == 0x14D4 && offsetof(Emitter, blend_factor) == 0x151C,
              "the fields the decompiled functions use");

}  // namespace game::model
