#pragma once
// MMATRIX (spec M9 §4): the game's matrix stack, a hand-written SSE library in the XBE section of that name
// (0x001BA8A0-0x001BBAA2), much like Sega's Ninja library.
//
// The stack lives in one block of matrices that 0x001BB690 allocates with XAPI's VirtualAlloc:
//   0x00264C04  the address of the "current cell", normally 0x00264C10
//   0x00264C10  the current cell: the address of the current matrix, which push and pop move by 64 bytes
//   0x00264C08  the address of the block's first matrix, a scratch matrix 0x001BAC70 and 0x001BB7C0 build in
//   0x00264C0C  the block's address, which 0x001BB720 frees
//   0x00264BA4  the address of the angle table: 4,096 (sin, cos) float pairs, indexed by 16-bit binary angles
// Every function reaches the current matrix through the current cell, as the original does, so a stack that the game
// restores with 0x001BB780 (another current cell) is followed.
//
// Matrices are 4x4 floats in rows. Row 3 holds the translation: a point (x, y, z) transforms to
// x * row0 + y * row1 + z * row2 + row3. The stack's matrices are 16-byte aligned (the original reads and writes them
// with MOVAPS); matrices the caller passes need not be (0x001BA8F0 checks).
//
// Conventions (spec M9-D3): most functions take their pointers in ECX and EDX (__fastcall) or floats on the stack
// (__cdecl); each declaration says which. The portable functions have none; game/hybrid binds them.
#include <xmem/guest.h>
#include <xmem/thread_tag.h>

#include <cstddef>
#include <cstdint>

#include "game/global.h"
#include "split/split.h"
#include "vector3.h"

namespace game::matrix {

struct Matrix {
    float m[4][4];   // m[row][column]
};
static_assert(sizeof(Matrix) == 64, "a matrix is 16 floats, as the original lays it out");

using Vector3 = game::Vector3;   // vector3.h

// The 12 bytes 0x001BB750 fills in and 0x001BB780 reads back: a tag and the stack's two addresses.
struct SavedStack {
    uint32_t tag;                     // 0x00000200: byte 1 is the version (2), bytes 2-3 must be 0
    xmem::GuestAddr current_cell;     // the value of 0x00264C04
    xmem::GuestAddr scratch;          // the value of 0x00264C08
};
static_assert(sizeof(SavedStack) == 12 && offsetof(SavedStack, current_cell) == 4 && offsetof(SavedStack, scratch) == 8,
              "three dwords at 0x00264BF8");

constexpr xmem::GuestAddr kCurrentCellPointer = 0x00264C04;
constexpr xmem::GuestAddr kScratchMatrix = 0x00264C08;
constexpr xmem::GuestAddr kStackBlock = 0x00264C0C;
constexpr xmem::GuestAddr kCurrentCell = 0x00264C10;
constexpr xmem::GuestAddr kAngleTable = 0x00264BA4;
constexpr xmem::GuestAddr kSavedStack = 0x00264BF8;

// Spec M19-D4: the stack's globals, 0x00264BF8..0x00264C13 (the saved-stack record, the current-cell pointer, the
// scratch matrix, the block and the current cell), exist twice while an overlapped draw job is open. The draw thread
// keeps the real ones, because the render library caches the address of the real cell variable (0x00154D94 stores a
// saved record's current_cell, 0x00264C10, in the device wrapper at +0x64, and reads the current matrix through it).
// The game thread, while a job is open (xmem::thread_tag() == xmem::kMatrixCopyTag), reaches a copy at
// g_copy_stack_globals, laid out by init_thread_stack over a block of its own; the overlap copies the real stack to it
// at each post and back at each join (copy_thread_stack). Every function that references these addresses is a
// decompiled row of this library (the 40 MMATRIX functions; the translation's references checked 2026-10-20), so
// routing their accesses through stack_global covers them all.
constexpr xmem::GuestAddr kStackGlobalsBegin = kSavedStack;   // 0x00264BF8
constexpr xmem::GuestAddr kStackGlobalsEnd = 0x00264C14;
constexpr uint32_t kStackGlobalsBytes = kStackGlobalsEnd - kStackGlobalsBegin;
// The game's depth: 0x0005F350 creates the stack with PUSH 0x10 (0x0005F373).
constexpr uint32_t kGameStackDepth = 16;
// Spec M25-D1: the split worker (xmem::kSplitWorkerTag) reaches its own copy of the math and matrix libraries' block,
// which these globals end (game/src/split/split.h).
inline xmem::GuestAddr g_copy_stack_globals = 0;
static_assert(kStackGlobalsBegin == split::kStackGlobalsBegin && kStackGlobalsEnd == split::kModuleEnd,
              "the stack globals end the split worker's module block");
inline xmem::GuestAddr stack_global_address(xmem::GuestAddr original) {
    const uint32_t tag = xmem::thread_tag();
    if (tag < xmem::kMatrixCopyTag) return original;   // the game thread (0) and the draw thread (1)
    if (tag == xmem::kMatrixCopyTag) return g_copy_stack_globals + (original - kStackGlobalsBegin);
    if (tag == xmem::kSplitWorkerTag) return split::g_worker.module + (original - split::kModuleBegin);
    return original;
}
template <typename T>
T& stack_global(xmem::GuestAddr original) {
    return *xmem::host<T>(stack_global_address(original));
}

// The current matrix: *(*0x00264C04). Defined here so it inlines: decompiled code reaches the current matrix through it
// at nearly every matrix call (M16 plan, survey item 8).
inline Matrix& current() {
    return **stack_global<xmem::GuestPtr<xmem::GuestPtr<Matrix>>>(kCurrentCellPointer);
}

// Spec M19-D4: lays out a thread's copy of the stack globals at `globals` (kStackGlobalsBytes of guest memory) over
// `block` ((depth rounded up to even) + 2 matrices of guest memory, 16-byte aligned), as create_stack lays out the
// originals: the scratch matrix first, a spare one, then the stack's matrices, all identity, the current cell at the
// first of them, the current-cell pointer at the copy's own cell, and a zeroed saved-stack record.
void init_thread_stack(xmem::GuestAddr globals, xmem::GuestAddr block, uint32_t depth);
// Spec M19-D4 (the D2 amendment): makes the stack whose globals are at `to` (laid out by init_thread_stack, `to_depth`
// deep) what the stack at `from` is now: the same depth, the matrices from the first cell to the current one, and the
// scratch matrix. False, copying nothing, when `from`'s cell pointer names another stack's cell (a stack swapped in by
// restore_stack) or `from` is deeper than `to` can hold.
bool copy_thread_stack(xmem::GuestAddr from, xmem::GuestAddr to, uint32_t to_depth);

// --- The stack (Task 7) ---
void load_identity();                              // 0x001BA8A0, cdecl: current = identity
void load(const Matrix* source);                   // 0x001BA8F0, fastcall: current = *source
void store(Matrix* destination);                   // 0x001BA950, fastcall: *destination = current
Matrix* current_matrix();                          // 0x001BA9B0, cdecl: returns the current matrix (EAX)
void push();                                       // 0x001BA9C0, cdecl: the next slot becomes a copy of current
void push_identity();                              // 0x001BAA00, cdecl: the next slot becomes identity
void pop();                                        // 0x001BAA50, cdecl: back to the previous slot
void reset_rotation();                             // 0x001BB3D0, cdecl: rows 0-2 become identity's
void get_translation(Vector3* out);                // 0x001BB410, fastcall: *out = row 3's x, y, z
void set_translation(const Vector3* translation);  // 0x001BB430, fastcall: row 3's x, y, z = *translation, or 0
void transpose();                                  // 0x001BB5E0, cdecl: current = its transpose
SavedStack* save_stack();                          // 0x001BB750, cdecl: fills 0x00264BF8, returns it (EAX)
uint32_t restore_stack(const SavedStack* saved);   // 0x001BB780, stdcall: an HRESULT (EAX)
uint32_t create_stack(uint32_t depth);             // 0x001BB690, stdcall: VirtualAlloc; S_OK or E_OUTOFMEMORY
uint32_t destroy_stack();                          // 0x001BB720, cdecl: VirtualFree's BOOL, or 0 (EAX)

// --- Translations, scales and transforms (Task 8) ---

// The 16 bytes 0x001BABA0 reads its batch from (ECX).
struct PointBatch {
    xmem::GuestAddr out;    // the first output: four floats, 16-byte aligned (written with MOVAPS)
    xmem::GuestAddr in;     // the first input point: three floats
    uint32_t out_stride;    // bytes from one output to the next
    uint32_t in_stride;     // bytes from one input to the next
};
static_assert(sizeof(PointBatch) == 16 && offsetof(PointBatch, in) == 4 && offsetof(PointBatch, out_stride) == 8 &&
                  offsetof(PointBatch, in_stride) == 12,
              "four dwords, as 0x001BABA0 reads them");

void translate(float x, float y, float z);              // 0x001BAA60, cdecl
void translate_by(const Vector3* v);                    // 0x001BAAA0, fastcall
void translate_back_by(const Vector3* v);               // 0x001BAAE0, fastcall
void translate_x(float s);                              // 0x001BB630, cdecl
void translate_y(float s);                              // 0x001BB650, cdecl
void translate_z(float s);                              // 0x001BB670, cdecl
void scale(float x, float y, float z);                  // 0x001BB230, cdecl
void scale_by(const Vector3* v);                        // 0x001BB270, fastcall
void scale_uniform(float s);                            // 0x001BB2B0, cdecl
void scale_x(float s);                                  // 0x001BB960, cdecl
void scale_y(float s);                                  // 0x001BB980, cdecl
void scale_z(float s);                                  // 0x001BB9A0, cdecl
void transform_point(Vector3* out, const Vector3* in);  // 0x001BAB20, fastcall
void transform_vector(Vector3* out, const Vector3* in); // 0x001BAC00, fastcall
void transform_points(const PointBatch* batch, uint32_t count);   // 0x001BABA0, fastcall

// --- Rotations and products (Task 9) ---

// The 16 bytes 0x001BAC70 reads (ECX): an axis and a binary angle.
struct AxisAngle {
    float x, y, z;
    int32_t angle;
};
static_assert(sizeof(AxisAngle) == 16 && offsetof(AxisAngle, angle) == 12, "four dwords, read whole with MOVUPS");

// The 16 bytes 0x001BB7C0 reads (ECX): a unit quaternion, w first.
struct Quaternion {
    float w, x, y, z;
};
static_assert(sizeof(Quaternion) == 16 && offsetof(Quaternion, x) == 4, "four floats, w first");

void rotate_x(int32_t angle);                 // 0x001BB2E0, fastcall (ECX)
void rotate_y(int32_t angle);                 // 0x001BB330, fastcall (ECX)
void rotate_z(int32_t angle);                 // 0x001BB380, fastcall (ECX)
void rotate_xyz(const int32_t* angles);       // 0x001BAC50, fastcall
void rotate_axis(const AxisAngle* axis);      // 0x001BAC70, fastcall
void rotate_quaternion(const Quaternion* q);  // 0x001BB7C0, fastcall
void multiply_left(const Matrix* left);       // 0x001BADB0, fastcall
void multiply_right(const Matrix* right);     // 0x001BAE90, fastcall

// --- Look-at, inverse and angles (spec M10 §4) ---
void look_at(const Vector3* eye, const Vector3* target, int32_t roll);   // 0x001BAF70, fastcall (roll on the stack)
void invert();                                                           // 0x001BB460, cdecl
void matrix_angles(int32_t* angles, uint32_t unused);                    // 0x001BB9C0, cdecl

}  // namespace game::matrix
