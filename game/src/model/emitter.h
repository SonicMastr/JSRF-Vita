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
    int32_t atlas_columns;                // +0x23C: the texture atlas columns; a quad texture step is 1 / this (0x0005FAF0, 0x0005FC40)
    int32_t atlas_rows;                   // +0x240: the atlas rows: a frame number is wrapped or clamped to it
    int32_t blended_int_244;              // +0x244: blended (truncated)
    uint8_t unknown_0x0248[0x4];
    int32_t capacity;                     // +0x24C: how many particles the emitter can hold (0x00060CB0, 0x00060A40, 0x00061F10)
    uint8_t unknown_0x0250[0xC];
    int32_t blended_int_25c;              // +0x25C: blended (truncated)
    float blended_float_260;              // +0x260: blended
    int32_t mode;                         // +0x264: how many bytes of vertex data a particle needs, by 0x00060A40: 0, 1 or 2
    float blended_float_268;              // +0x268: blended
    uint8_t unknown_0x026C[0x60];
    float blended_float_2cc;              // +0x2CC: blended
    int32_t blended_int_2d0;              // +0x2D0: blended (truncated)
    uint8_t unknown_0x02D4[0x4];
    float blended_float_2d8;              // +0x2D8: blended
    int32_t blended_int_2dc;              // +0x2DC: blended (truncated)
    uint8_t unknown_0x02E0[0x300];
    int32_t wrap_frames;                  // +0x5E0: non-zero: a frame number wraps around the atlas rows, else it stops at the last
    uint8_t unknown_0x05E4[0x18];
    int32_t space_mode;                   // +0x5FC: 1: positions are relative to the definition position (0x00060300, 0x00061F10)
    uint8_t unknown_0x0600[0x6C];
};
static_assert(offsetof(Definition, position) == 0x100 && offsetof(Definition, direction) == 0x10C && offsetof(Definition, blended_floats_a) == 0x118 &&
                  offsetof(Definition, key_values) == 0x13C && offsetof(Definition, colour_keys) == 0x16C && offsetof(Definition, component_times) == 0x19C &&
                  offsetof(Definition, component_modes) == 0x1CC && offsetof(Definition, colour_times) == 0x1E4 && offsetof(Definition, colour_modes) == 0x1F4 &&
                  offsetof(Definition, blended_float_1fc) == 0x1FC && offsetof(Definition, blended_int_210) == 0x210 && offsetof(Definition, blended_float_218) == 0x218 &&
                  offsetof(Definition, blended_int_21c) == 0x21C && offsetof(Definition, blended_floats_b) == 0x220 && offsetof(Definition, blended_floats_c) == 0x230 &&
                  offsetof(Definition, atlas_columns) == 0x23C && offsetof(Definition, atlas_rows) == 0x240 && offsetof(Definition, blended_int_244) == 0x244 &&
                  offsetof(Definition, capacity) == 0x24C && offsetof(Definition, blended_int_25c) == 0x25C && offsetof(Definition, blended_float_260) == 0x260 &&
                  offsetof(Definition, mode) == 0x264 && offsetof(Definition, blended_float_268) == 0x268 && offsetof(Definition, blended_float_2cc) == 0x2CC &&
                  offsetof(Definition, blended_int_2d0) == 0x2D0 && offsetof(Definition, blended_float_2d8) == 0x2D8 && offsetof(Definition, blended_int_2dc) == 0x2DC &&
                  offsetof(Definition, wrap_frames) == 0x5E0 && offsetof(Definition, space_mode) == 0x5FC,
              "the fields the decompiled functions use");

struct Particle {
    Vector3 position;                     // +0x00: x, y, z (0x00061F10 reads them)
    uint8_t unknown_0x000C[0x20];
    int32_t life;                         // +0x2C: frames to live; negative: for ever (0x000612D0)
    int32_t age;                          // +0x30: frames lived (0x000612D0 counts it up; 0x000613F0 and 0x000619D0 read it)
    uint8_t unknown_0x0034[0x44];
    xmem::GuestAddr extra;                // +0x78: a block 0x000612D0 frees with the particle, or 0
    uint8_t unknown_0x007C[0x4];
    uint16_t frame_period;                // +0x80: frames a texture frame lasts, 0: the particle keeps its first frame (0x0005FAF0)
};
static_assert(offsetof(Particle, position) == 0x0 && offsetof(Particle, life) == 0x2C && offsetof(Particle, age) == 0x30 &&
                  offsetof(Particle, extra) == 0x78 && offsetof(Particle, frame_period) == 0x80,
              "the fields the decompiled functions use");

struct Pair {
    int32_t id;                           // +0x00: the component 0x00060300 matches
    float value;                          // +0x04: the bound it tests the range against
};
static_assert(offsetof(Pair, id) == 0x0 && offsetof(Pair, value) == 0x4,
              "the fields the decompiled functions use");

struct Emitter {
    task::Task task;                      // +0x00: the root class
    uint8_t unknown_0x0040[0xC];
    int32_t particle_count;               // +0x4C: how many particles are alive (0x000612D0 counts it down)
    uint8_t unknown_0x0050[0x4];
    int32_t tick_count;                   // +0x54: ticks 0x000612D0 ran without the emitter ending
    uint8_t unknown_0x0058[0x1C];
    xmem::GuestAddr quad_vertices;        // +0x74: four 20-byte vertices a particle (0x0005FAF0 fills them)
    xmem::GuestAddr triangle_vertices;    // +0x78: six 24-byte vertices a particle (0x0005FC40 fills them)
    xmem::GuestPtr<float> sort_keys;      // +0x7C: a float for each visible particle: its depth (0x00061F10)
    xmem::GuestPtr<int32_t> sort_values;  // +0x80: the particle index each key belongs to
    uint8_t unknown_0x0084[0x4];
    xmem::GuestPtr<float> offsets;        // +0x88: three floats a particle: what 0x000619D0 adds to its values
    xmem::GuestPtr<uint8_t> frame_starts; // +0x8C: the texture frame each particle starts at
    int32_t sorted_count;                 // +0x90: how many keys 0x00061F10 stored
    matrix::Matrix view_matrix;           // +0x94: loaded by 0x0005FE80 to put the position in view space; its third column is the depth
    uint8_t unknown_0x00D4[0x50];
    int32_t flag_124;                     // +0x124: set to 1 by the constructor
    int32_t pair_count;                   // +0x128: how many Pairs are in use
    Pair pairs[6];                        // +0x12C: 0x00060300 looks a component up here
    int32_t visible_ticks;                // +0x15C: 0x0005FE80 counts the ticks the emitter was in range
    float alpha;                          // +0x160: 0x000613F0 scales the colour top byte by it unless it is exactly 1.0
    uint8_t unknown_0x0164[0xC];
    uint32_t chain_id;                    // +0x170: what 0x000606C0 and its siblings look an emitter up by (task::ChainedTask)
    uint32_t next_chain_id;               // +0x174: the next emitter of the chain, or 0
    uint8_t unknown_0x0178[0x4];
    Definition definition;                // +0x17C: the live definition
    Definition blend_from;                // +0x7E8: 0x00060E80 blends these two into `definition`
    Definition blend_to;  // +0xE54
    uint8_t unknown_0x14C0[0xC];
    int32_t duration;                     // +0x14CC: frames the emitter runs; negative: for ever (task::ChainedTask::chain_state)
    int32_t age;                          // +0x14D0: frames it has run
    xmem::GuestPtr<xmem::GuestPtr<Particle>> particles; // +0x14D4: an array of the capacity (+0x3C8) particle pointers; null for a free slot
    uint8_t unknown_0x14D8[0x44];
    float blend_factor;                   // +0x151C: 0: all blend_from, 1: all blend_to
    int32_t keep_alive;                   // +0x1520: non-zero: the emitter does not end when its particles are gone (0x00060930 sets it)
    int32_t kind;                         // +0x1524: an index into the table at 0x001FA200 (40 bytes each; flags at +4)
    uint8_t unknown_0x1528[0x4];
    int32_t active;                       // +0x152C: 0x000612D0 ages the particles only while this is non-zero
    uint8_t unknown_0x1530[0x14];
    float fade_start;                     // +0x1544: the distance at which 0x0005FE80 starts to fade the emitter
    float fade_end;                       // +0x1548: the distance at which it has faded away
};
static_assert(offsetof(Emitter, task) == 0x0 && offsetof(Emitter, particle_count) == 0x4C && offsetof(Emitter, tick_count) == 0x54 &&
                  offsetof(Emitter, quad_vertices) == 0x74 && offsetof(Emitter, triangle_vertices) == 0x78 && offsetof(Emitter, sort_keys) == 0x7C &&
                  offsetof(Emitter, sort_values) == 0x80 && offsetof(Emitter, offsets) == 0x88 && offsetof(Emitter, frame_starts) == 0x8C &&
                  offsetof(Emitter, sorted_count) == 0x90 && offsetof(Emitter, view_matrix) == 0x94 && offsetof(Emitter, flag_124) == 0x124 &&
                  offsetof(Emitter, pair_count) == 0x128 && offsetof(Emitter, pairs) == 0x12C && offsetof(Emitter, visible_ticks) == 0x15C &&
                  offsetof(Emitter, alpha) == 0x160 && offsetof(Emitter, chain_id) == 0x170 && offsetof(Emitter, next_chain_id) == 0x174 &&
                  offsetof(Emitter, definition) == 0x17C && offsetof(Emitter, blend_from) == 0x7E8 && offsetof(Emitter, blend_to) == 0xE54 &&
                  offsetof(Emitter, duration) == 0x14CC && offsetof(Emitter, age) == 0x14D0 && offsetof(Emitter, particles) == 0x14D4 &&
                  offsetof(Emitter, blend_factor) == 0x151C && offsetof(Emitter, keep_alive) == 0x1520 && offsetof(Emitter, kind) == 0x1524 &&
                  offsetof(Emitter, active) == 0x152C && offsetof(Emitter, fade_start) == 0x1544 && offsetof(Emitter, fade_end) == 0x1548,
              "the fields the decompiled functions use");

}  // namespace game::model
