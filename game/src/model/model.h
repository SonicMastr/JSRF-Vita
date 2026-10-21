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
