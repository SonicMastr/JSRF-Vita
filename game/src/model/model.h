#pragma once
// The models' animation data and the particle emitters of the source files at 0x0005B000-0x00062000 (spec M20, batch
// "model data"). Two groups of functions live there:
//   - the key-frame tracks the model walker (0x0005E9B0, a native body) and its helpers read: a track set holds two
//     tracks of 16-byte vector keys and two of 8-byte angle keys, and 0x0005DC90 samples them at a time (tracks.cpp);
//   - the emitter: a task of a derived class (task::Task first, chain id at +0x170) that owns an array of particles
//     and fades their colour, scale and texture frames over their lives (emitter_*.cpp).
// What the emitter draws is not known, so most fields are named for what the code does with them [I].
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "matrix/matrix.h"
#include "model/emitter.h"
#include "task/task.h"
#include "vector3.h"

namespace game::model {

// Constants in the XBE's data the code reads as the original does.
constexpr xmem::GuestAddr kZero = 0x001C43D0;           // 0.0f
constexpr xmem::GuestAddr kHalf = 0x001C4550;           // 0.5f
constexpr xmem::GuestAddr kOne = 0x001C4578;            // 1.0f
constexpr xmem::GuestAddr kMinusOne = 0x001C4574;       // -1.0f
constexpr xmem::GuestAddr kUnsignedBias = 0x001C4558;   // 4294967296.0f: added after FILD of a dword that is negative
constexpr xmem::GuestAddr kDegreesToAngle = 0x001C4C6C; // 182.04445f: binary angle units (65536) per degree
constexpr xmem::GuestAddr kNegativeZero = 0x001CAFF8;   // -0.0f
constexpr xmem::GuestAddr kNinety = 0x001CB080;         // 90.0f: the degrees of a quarter turn, which an ease scales by

// --- Key-frame tracks (tracks.cpp) ---

// A key of a vector track: a time and the vector there.
struct VectorKey {
    int32_t time;
    Vector3 value;
};
static_assert(sizeof(VectorKey) == 16 && offsetof(VectorKey, value) == 4, "0x0005DC90 steps by 0x10 and reads +4");

// A key of an angle track: a time and a binary angle.
struct AngleKey {
    int32_t time;
    int32_t angle;
};
static_assert(sizeof(AngleKey) == 8 && offsetof(AngleKey, angle) == 4, "0x0005DC90 indexes by 8 and reads +4");

// What 0x0005DC90 reads through the pointer its second argument holds: four optional tracks (null: not sampled) and
// their key counts. Keys are in time order; times are unsigned.
struct TrackSet {
    xmem::GuestPtr<VectorKey> vector_keys[2];   // +0x00, +0x04
    xmem::GuestPtr<AngleKey> angle_keys[2];     // +0x08, +0x0C
    int32_t vector_counts[2];                   // +0x10, +0x14
    int32_t angle_counts[2];                    // +0x18, +0x1C
};
static_assert(offsetof(TrackSet, angle_keys) == 0x08 && offsetof(TrackSet, vector_counts) == 0x10 &&
                  offsetof(TrackSet, angle_counts) == 0x18 && sizeof(TrackSet) == 0x20,
              "the fields 0x0005DC90 reads");

// What 0x0005DC90 writes: a copy of a 0x40-byte record whose first 0x20 bytes the sampled tracks replace.
struct Pose {
    Vector3 vector_a;     // +0x00: track 0's vector, through the current matrix
    Vector3 vector_b;     // +0x0C: track 1's
    int32_t angle_a;      // +0x18: track 2's angle
    int32_t angle_b;      // +0x1C: track 3's
    uint32_t rest[8];     // +0x20: the source's, unchanged
};
static_assert(offsetof(Pose, vector_b) == 0x0C && offsetof(Pose, angle_a) == 0x18 && offsetof(Pose, angle_b) == 0x1C &&
                  sizeof(Pose) == 0x40,
              "0x0005DC90 copies 16 dwords and writes +0x00-+0x1F");

// 0x0005DC90, cdecl (RET 0, the caller pops four arguments): copies `source` to `out`, then replaces each of the four
// sampled fields whose track exists in `*tracks` with the track at `time`:
//   - a vector track gives the vector of the last key at or before `time` (counted from the track's first key), or the
//     blend of it and the next key by the time since it, through the current matrix (matrix::transform_point);
//   - an angle track gives the same for a binary angle, taking the short way round the circle.
// A track whose search runs off its start reads before it, as the original does. Nothing is returned.
void sample_tracks(const Pose* source, const xmem::GuestPtr<TrackSet>* tracks, float time, Pose* out);

// --- Angles (euler.cpp) ---

// Three 16-bit angles of a key (binary angles, 65536 to a turn).
struct Euler16 {
    int16_t x, y, z;
};
static_assert(sizeof(Euler16) == 6, "the walker steps through them by 6 bytes");

// 0x0005D3B0: the angles `t` of the way from `from` (EDX) to `to` (ECX), written to `out` as three 32-bit values. At
// t = 0 they are `from`'s, at t = 1 `to`'s (compares with 0.0 and 1.0 exactly); otherwise each is from + trunc(step * t)
// with the step the 16-bit difference. With `shortest` non-zero the differences are also taken with `to` moved half a
// turn, and the smaller sum of absolute values is used (the walker passes whether its end index is before its start).
// ECX, EDX and three stack dwords (RET 0, the caller pops them): bound by no row yet, since the hybrid host has no
// binding for a callee that leaves its stack arguments to the caller (model/README.md).
void blend_euler16(const Euler16* to, const Euler16* from, int32_t* out, float t, uint32_t shortest);

// --- Emitters (emitter.h) ---

// 0x00060E80, thiscall with no stack arguments (fastcall of the emitter): blends the definitions at +0x7E8 and +0xE54 into
// the live one at +0x17C by +0x151C: each field (1 - w) * from + w * to, in doubles; the integer fields truncated (_ftol).
// Of the three keys of values only the first two components are blended.
void blend_definitions(Emitter* self);

// --- Particles each frame (emitter_sort.cpp, emitter_tick.cpp) ---

// The table the emitter's kind indexes: 40-byte entries from 0x001FA200, flags at +4 (bit 4: the emitter ends with its
// last particle; bit 8: 0x0005FD90 lets it run).
constexpr xmem::GuestAddr kKindTable = 0x001FA200;

// 0x00060470, thiscall (RET 0xC): a quicksort of sort_keys[low..high] with sort_values moved alongside, the pivot the mean of
// the first and last keys. `descending` 0 sorts ascending, any other value descending. A NaN key stops both scans, so
// where it sits is unspecified but the original's; there is no bound on the scans.
void sort_depths(Emitter* self, int32_t descending, int32_t low, int32_t high);

// 0x00061F10, thiscall with no stack arguments (fastcall of the emitter): fills sort_keys and sort_values with the depth
// (through the view matrix's third column) and index of each particle in front of the viewer, in index order, counts them in
// sorted_count and, with two or more, sorts them descending.
void sort_visible_particles(Emitter* self);

// 0x000612D0, thiscall with no stack arguments: ages every particle by one frame and frees those whose life is over
// (including their extra block), then ages the emitter; an emitter of a kind with flag 4 whose duration is over, with no
// particle left and keep_alive 0, is killed with its children. Frees memory in the kernel (the CRT's free).
void tick_particles(Emitter* self);

// 0x0005FE80, thiscall with no stack arguments: fades the emitter by its distance in the view plane (the definition's position
// through the view matrix, on the matrix stack): alpha 0 and EAX 0 beyond fade_end; otherwise alpha 1 within fade_start and
// 1 - (distance - fade_start) / (fade_end - fade_start) past it, EAX 1, and visible_ticks counts the tick.
uint32_t fade_by_distance(Emitter* self);

// 0x00060300, thiscall (RET 0x18): looks `component` up in the emitter's table of pairs (id, value) for the first whose id
// it is, writes the value to *out, and tests the range [first - first_margin, second - second_margin] and
// [first + first_margin, second + second_margin] against it: -1 when the first range is below the value and the second
// above (first - margin <= value <= second - margin), 1 for the second range's likewise, else the next pair; 0 when none. In
// space_mode 1 `first` and `second` are first moved by the definition's position along the component's axis, and the value
// written for -1 and 1 has it taken off again.
int32_t locate_pair(Emitter* self, uint32_t component, float first, float second, float* out, float first_margin,
                    float second_margin);

// 0x00060A40, stdcall (RET 4): the allocation size the game needs for an emitter with `definition`: 0x1558 bytes, plus 181
// for each of up to min(capacity, ((a + 1) * b * c) / 60 + 1) particles, 12 for each of the a, and 16, 24 or 112 more for
// each particle by the definition's mode (0, 1, 2).
uint32_t emitter_bytes(const Definition* definition);

// --- Particle sprites (sprites.cpp) ---

// The four 20-byte vertices (x, y, z, colour, ...) 0x0005FAF0 starts a quad from: 0x001CAFA8.
constexpr xmem::GuestAddr kQuadTemplate = 0x001CAFA8;

// 0x0005FAF0, thiscall (RET 8): fills slot `slot` (0x50 bytes at quad_vertices + slot * 0x50) with the quad of particle
// `particle_index`: the template's four vertices with the texture coordinates of the atlas cell the particle shows. The cell
// follows from its age over its frame_period (0: its start frame only), added to its start frame, wrapped around or clamped
// to the atlas's rows, and split by the columns; a cell is 1 / columns across.
void write_sprite_quad(Emitter* self, int32_t slot, int32_t particle_index);

// 0x0005FC40, thiscall (RET 8): the same cell as two triangles of 24-byte vertices at triangle_vertices + slot * 0x90 (the
// texture coordinates at +0x10 and +0x14 of each; nothing else is written).
void write_sprite_triangles(Emitter* self, int32_t slot, int32_t particle_index);

// --- Billboards (billboards.cpp) ---

// A vertex of a billboard: a position, a colour and two texture coordinates (floats, kept as bits: the originals store the
// constants 0 and 1.0 as dwords).
struct BillboardVertex {
    float x, y, z;
    uint32_t colour;
    uint32_t u_bits;
    uint32_t v_bits;
};
static_assert(sizeof(BillboardVertex) == 0x18, "0x00060010 steps by 0x18");

// 0x00060010, stdcall (RET 0x18; ECX is not read): the six vertices (0x90 bytes) of two triangles around `centre`, each corner
// centre + size * basis[3k..3k+2] for the sets 6, 0, 3 and 9 (the fourth and fifth vertices copy the first and the third),
// texture coordinates (0,1), (0,0), (1,0) and (1,1), all with `colour`. The fifth stack argument is not read. Each
// coordinate is a double sum of a double product, rounded to a float once. Returns nothing (EAX is a pointer past the last
// vertex, which no caller reads).
void write_scaled_billboard(BillboardVertex* out, const Vector3* centre, const float basis[12], float size, float unused,
                            uint32_t colour);

// 0x00060120, stdcall (RET 0x10; ECX is not read): the same six vertices with the corners centre + basis[6..8],
// centre - basis[9..11], centre - basis[6..8] and centre + basis[9..11].
void write_axes_billboard(BillboardVertex* out, const Vector3* centre, const float basis[12], uint32_t colour);

// --- Animation frames (frame.cpp) ---

// An animation header whose frame count is an unsigned dword at +4 (0x0005DF50; motion::AnimationHeader's is a word at +2).
struct FrameCountHeader {
    uint8_t unknown_0x00[4];
    int32_t count;   // +0x04: FILD, then 2^32 added when negative
};
static_assert(offsetof(FrameCountHeader, count) == 4, "FILD dword ptr [EDX+4]");

// 0x0005DF50, cdecl: *frame += step (rounded to a float), then as motion::advance_frame (0x0005E030): the loop mode
// (clamp == 0) subtracts the count while the frame is at or past it and adds it while the frame is below 0, and returns 0;
// any other mode holds the frame in [0, count - 1] and returns 1 when it clamped.
uint32_t advance_frame_wide(const FrameCountHeader* header, float* frame, float step, uint32_t clamp);

// --- Chains of emitters (emitter_chain.cpp) ---
// The emitters are children of one manager task (the game's task 0xE8); each names the next of its chain by chain id. These
// walk the chain that starts at `id`: each emitter found by its chain id, then the one its next_chain_id names, and stop
// where an id is not found.

// 0x000606C0, thiscall (RET 8): sets each emitter's definition position.
void set_chain_position(task::Task* manager, uint32_t id, const Vector3* position);
// 0x00060730, thiscall (RET 8): normalises *direction in place (0x0014C410, once for each emitter) and copies it into each
// emitter's definition direction.
void set_chain_direction(task::Task* manager, uint32_t id, Vector3* direction);
// 0x000609E0, thiscall (RET 8): sets each emitter's blend factor to the dword given.
void set_chain_blend_factor(task::Task* manager, uint32_t id, uint32_t blend_factor_bits);
// 0x00060930, thiscall (RET 8): sets each emitter's keep_alive and restarts its age at 0.
void set_chain_keep_alive(task::Task* manager, uint32_t id, int32_t keep_alive);
// 0x000609A0, thiscall (RET 4): 1 when no emitter has the chain id (and 0 when one has), also stored at 0x00251DD4.
uint32_t chain_missing(task::Task* manager, uint32_t id);
// 0x00060810, thiscall (RET 4): kills the chain from `id`: the rest of it first (when the next id names an emitter), then the
// emitter and its children (0x00011BE0, 0x00011C20). Kills tasks, which no footprint can bound.
void kill_chain(task::Task* manager, uint32_t id);
// 0x00060870, thiscall (RET 4): kills the chain of every emitter of this kind.
void kill_kind(task::Task* manager, int32_t kind);
// 0x000608B0, thiscall with no stack arguments: kills the chain of every emitter.
void kill_all_chains(task::Task* manager);
// The cdecl wrappers the rest of the game calls, each finding the manager (the game's task 0xE8, 0x000128C0) first and doing
// nothing without one: 0x00060B10, 0x00060B40, 0x00060B70 (task::clear_chain, 0x000607B0), 0x00060BA0, 0x00060C60, 0x00060C90.
void set_game_chain_position(uint32_t id, const Vector3* position);
void set_game_chain_direction(uint32_t id, Vector3* direction);
void clear_game_chain(uint32_t id);
void kill_game_chain(uint32_t id);
void kill_game_kind(int32_t kind);
void kill_game_chains();

// --- Timelines (timeline.cpp) ---

// 0x000619D0, thiscall (RET 8), the result left in ST0 as a double: the value of one component (0 to 2) of particle
// `particle` at its age, from the three keys of the live definition (key_values[0..2][component], at the times
// component_times[0..3][component]) plus the particle's own offset (offsets[particle * 3 + component]). Before the first
// time and after the last the first key; between the first two the blend toward the second, the second key held until the
// third time, then the blend toward the third. A blend's mode (component_modes[span][component]): 0 linear, 1 the sine of
// the fraction's angle (0 to 90 degrees), 2 one minus its cosine; any other mode gives the offset alone.
double component_value(Emitter* self, int32_t particle, int32_t component);

// 0x000613F0, thiscall (RET 4): the packed colour (one byte for each of four channels, first channel in the top byte) of
// particle `particle` at its age, from the three colour keys at the times colour_times[0..3] in the same way (a hold of the
// first key before the first time, a blend, a hold of the second, a blend, and the third key after the fourth time).
// A held key's channels are packed as they are (no mask: a channel past 255 spills into the next); a blend's are masked
// to 16 bits first. The top byte is then scaled by the emitter's alpha unless that is exactly 1.0.
uint32_t particle_colour(Emitter* self, int32_t particle);

// --- Vectors (rotation.cpp) ---

// 0x00060220, stdcall (RET 0x14; ECX is overwritten before it is read): the unit quaternion (w first) of a rotation of
// `degrees` about the axis (axis_x, axis_y, axis_z), which the caller passes as three floats on the stack. The angle is
// halved and turned to a binary angle (truncated) to read the angle table; the sine times the axis is the vector part,
// the cosine is w, and the four are scaled by 1 / their length (a square root of the float sum, then a double divide).
// Returns `out` (EAX).
matrix::Quaternion* axis_angle_quaternion(matrix::Quaternion* out, float axis_x, float axis_y, float axis_z, float degrees);

// 0x0005FDB0, stdcall (RET 0x10): a unit vector at right angles to (x, y, z), written to `out`: the first of y, z, x that
// is not zero decides (1, -x/y, 0), (1, 0, -x/z) or (-0.0 * y/x, 1, 0); all zero gives the zero vector normalised. Returns
// `out` (EAX).
Vector3* perpendicular_unit(Vector3* out, float x, float y, float z);

}  // namespace game::model
