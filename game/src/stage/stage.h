#pragma once
// The stage (world) renderer: the code of one source file at 0x00066xxx-0x0006FFFF (spec M20, plan B4). It draws the
// stage's blocks, which the visibility mask selects, through the render device wrapper at *(0x00251D6C), and keeps
// the per-block ground and collision lists the stage's characters stand on. What each class is for is known only
// from its code [I], so fields are named for what the decompiled functions do with them, and the rest are padding.
//
// Calls the original makes through a vtable (the device wrapper's, a model's) or to a function that is not decompiled
// yet go through game::guest (spec M20-D2); the others are plain C++ calls of the decompiled rows (the matrix
// stack, the math library, the volume test).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "draw/draw.h"
#include "matrix/matrix.h"
#include "vector3.h"

namespace game::stage {

using xmem::GuestAddr;
using xmem::GuestPtr;

// --- The render device wrapper and its cached state (the passes' globals) ---

// *(0x00251D6C) is the device wrapper: an object whose vtable's slots 0x110, 0x11C, 0x124, 0x138 and 0x144 take
// (wrapper, value) in the COM style (stdcall, the wrapper first; slot 0x144 takes two values). The passes cache the
// last value they set in a game global and call the slot only when it changes (spec M20: the pilot's device).
constexpr GuestAddr kDeviceWrapperPointer = 0x00251D6C;
constexpr uint32_t kDeviceSlot110 = 0x110, kDeviceSlot11C = 0x11C, kDeviceSlot124 = 0x124, kDeviceSlot138 = 0x138,
                   kDeviceSlot144 = 0x144;
constexpr GuestAddr kCacheState110 = 0x00251D80;   // last value set through slot 0x110
constexpr GuestAddr kCacheMaterial = 0x001FA1CC;   // last value set through slot 0x11C (a part's material)
constexpr GuestAddr kCacheState124 = 0x001FA1D0;   // last value set through slot 0x124
constexpr GuestAddr kCacheState138 = 0x00251D84;   // last value set through slot 0x138
constexpr GuestAddr kCacheState144 = 0x00251D54;   // last value set through slot 0x144 (-1 when unset)
// The visibility mask of the blocks the camera can see: 256 bits, bit n of dword n / 32 (set by 0x0006A970).
constexpr GuestAddr kVisibleBlockMask = 0x0020C6C8;
// Five dwords the passes pair with the five sky models' slots (0x0006A770 hands one to each).
constexpr GuestAddr kSkyModelArguments = 0x0020C638;

// --- The stage's blocks (the geometry file's records) ---

// One block, 0x154 bytes: its own convex volume first (draw::Volume's layout, 0x90 bytes), then the volumes of its
// parts and the blocks it links to. 0x0006A970 and 0x0006AAA0 test a point against these.
struct StageBlock {
    draw::Volume volume;                // +0x00: six points and six normals
    GuestAddr parts;                    // +0x90: an array of count * 0x90 bytes, each a draw::Volume
    uint32_t part_count;                // +0x94
    GuestPtr<uint32_t> links;           // +0x98: the indices of the blocks that become visible with this one
    uint32_t link_count;                // +0x9C
    uint8_t unknown_0xA0[0x154 - 0xA0];
};
static_assert(offsetof(StageBlock, parts) == 0x90 && offsetof(StageBlock, part_count) == 0x94 &&
                  offsetof(StageBlock, links) == 0x98 && offsetof(StageBlock, link_count) == 0x9C &&
                  sizeof(StageBlock) == 0x154,
              "0x0006A970 and 0x0006AAA0 index the blocks by 0x154 and read these fields");

// The block array's header: +4 the blocks, +8 how many.
struct StageBlocks {
    uint8_t unknown_0x00[4];
    GuestPtr<StageBlock> blocks;   // +0x04
    int32_t count;                 // +0x08: signed, as 0x0006AAA0 tests it (JL, JGE)
};
static_assert(offsetof(StageBlocks, blocks) == 4 && offsetof(StageBlocks, count) == 8, "0x0006A970");

// The visibility class: the stage's blocks and which of them the last point sees. 0x0006A970 clears the 8 mask
// dwords and sets the bit of every block linked to the block that holds the point.
struct Visibility {
    uint8_t unknown_0x00[4];
    GuestPtr<StageBlocks> stage;   // +0x04
    uint32_t mask[8];              // +0x08: one bit per block, 256 in all
};
static_assert(offsetof(Visibility, stage) == 4 && offsetof(Visibility, mask) == 8, "0x0006A970");

// 0x0006AC10 (thiscall, RET 4): 1 when block `index` is set in the mask, else 0 (a negative index is 0). The index is
// not bounded by the 256 bits: the test reads the dword at +8 + (index >> 5) * 4 wherever that is.
uint32_t is_block_visible(const Visibility* self, int32_t index);
// 0x0006AAA0 (thiscall, RET 8): the index of the block whose own volume and one of whose part volumes hold `point`: the
// block `hint` when it does, else the first one that does; -1 when none does.
int32_t find_block_at(const Visibility* self, const Vector3* point, int32_t hint);
// 0x0006A970 (thiscall, RET 4): clears the mask, finds the first block that holds `point` (through its own volume and
// one of its parts') and sets the bit of every block that block links to.
void update_visibility(Visibility* self, const Vector3* point);

// --- The drawing class (the passes) ---

// One thing to draw in a block, 0x50 bytes: its matrix (applied with 0x001BADB0 in the passes that move it), the part
// it draws, and the pass it belongs to.
struct StageItem {
    matrix::Matrix matrix;   // +0x00
    uint32_t part;           // +0x40: the index into the part table (StageDraw::parts)
    uint32_t kind;           // +0x44: the pass: 0 (0x0006B6A0), 3 (0x0006B8F0) or 2 (0x0006BA80) draws it
    uint8_t unknown_0x48[4];
    uint32_t dword_0x4C;     // +0x4C: 0x0006A7C0 copies it into the part's model (+0x5C)
};
static_assert(offsetof(StageItem, part) == 0x40 && offsetof(StageItem, kind) == 0x44 &&
                  offsetof(StageItem, dword_0x4C) == 0x4C && sizeof(StageItem) == 0x50,
              "the passes step the items by 0x50 and read these fields");

// A part: the material the device is given and the model object the pass draws, in records of 0x14 bytes.
struct StagePart {
    uint8_t unknown_0x00[8];
    uint32_t material;    // +0x08: the argument of device slot 0x11C
    GuestAddr model;      // +0x0C: the object whose vtable slot 0x14 draws it; 0 for none
    uint8_t unknown_0x10[4];
};
static_assert(offsetof(StagePart, material) == 8 && offsetof(StagePart, model) == 0x0C && sizeof(StagePart) == 0x14,
              "the passes index the parts by index * 5 * 4 (LEA, LEA)");

// A block's items: where they are and how many (8 bytes; the list's entry n is at runs + n * 8).
struct ItemRun {
    GuestPtr<StageItem> items;   // +0x00
    uint32_t count;              // +0x04
};
static_assert(sizeof(ItemRun) == 8, "indexed by block * 8");

// The blocks' item runs: +0 the runs (one per block), +8 how many blocks.
struct ItemRunList {
    GuestPtr<ItemRun> runs;   // +0x00
    uint8_t unknown_0x04[4];
    uint32_t count;           // +0x08
};
static_assert(offsetof(ItemRunList, count) == 8, "the passes' block loops compare against [list + 8]");

// A node of the items waiting to be drawn (0x0006A7C0), sorted by 0x0006A8D0.
struct PendingNode {
    GuestPtr<StageItem> item;   // +0x00
    uint8_t unknown_0x04[4];
    uint32_t key;               // +0x08: the sort key (a byte of it per radix pass)
    GuestAddr next;             // +0x0C: the next node, 0 at the end
};
static_assert(offsetof(PendingNode, key) == 8 && offsetof(PendingNode, next) == 0x0C, "0x0006A8D0, 0x0006A7C0");

constexpr uint32_t kPendingBuckets = 0x100;   // 0x0006A8D0: one bucket per value of a key byte (MOV ECX,0x100)

// The stage's drawing class. `current_set` selects, among the double-buffered sky slots, the five of the frame
// (0x0006B6A0 and 0x0006A770 index them 5 * current_set + n).
struct StageDraw {
    uint8_t unknown_0x00[0x10];
    GuestPtr<ItemRunList> runs;    // +0x10: the items of each block
    GuestPtr<StagePart> parts;     // +0x14: the part table
    uint8_t unknown_0x18[0x0C];
    GuestAddr pending_first;       // +0x24: the first node waiting to be drawn
    GuestAddr pending_last_link;   // +0x28: the address of the last node's `next`, or of pending_first when empty
    GuestAddr bucket_first[kPendingBuckets];       // +0x2C
    GuestAddr bucket_last_link[kPendingBuckets];   // +0x42C
    uint8_t unknown_0x82C[0xC44 - 0x82C];
    uint32_t current_set;          // +0xC44
};
static_assert(offsetof(StageDraw, runs) == 0x10 && offsetof(StageDraw, parts) == 0x14 &&
                  offsetof(StageDraw, pending_first) == 0x24 && offsetof(StageDraw, pending_last_link) == 0x28 &&
                  offsetof(StageDraw, bucket_first) == 0x2C && offsetof(StageDraw, bucket_last_link) == 0x42C &&
                  offsetof(StageDraw, current_set) == 0xC44,
              "0x0006A8D0 and the passes");
// The dword arrays the sky draw reads at 5 * current_set + n (0x0006B6A0, 0x0006A770): the objects it draws at +0x82C
// (draw: vtable slot 0x14 with the dword of +0x9BC and the dword of +0xA84), the data object of +0x9BC, and the dword
// of +0xA84 that 0x0005E030 updates from it.
constexpr uint32_t kSkyDrawables = 0x82C, kSkyData = 0x9BC, kSkyState = 0xA84;
constexpr uint32_t kSkyModelCount = 5;
constexpr GuestAddr kUpdateSkyModel = 0x0005E030;   // cdecl (data, state slot, argument, 0); not decompiled yet

// The passes. Each draws through the device wrapper (kDeviceWrapperPointer) and the parts' models, so each is
// lockstep-only. All are thiscalls with no stack argument (bound as fastcall of the object) and return nothing.
// 0x0006B6A0: pass 0, the sky and the opaque items of the visible blocks.
void draw_pass_0(StageDraw* self);
// 0x0006B8F0: pass 1, the visible blocks' items of kind 3.
void draw_pass_1(StageDraw* self);
// 0x0006BA80: passes 0x11 and 0x12, the visible blocks' items of kind 2, each moved by its matrix.
void draw_pass_11(StageDraw* self);
// 0x0006A7C0: pass 8, the pending items, each moved by its matrix.
void draw_pass_8(StageDraw* self);
// 0x0006A8D0 (thiscall, RET 4): one pass of a radix sort of the pending list by the byte of the key at `shift`, which
// leaves it descending by that byte (the task manager's sort list does the same: task::radix_pass_descending).
void sort_pending_pass(StageDraw* self, uint32_t shift);
// 0x0006A770: hands each of the five sky models of the current set its draw arguments (0x0005E030).
void update_sky_models(StageDraw* self);

// --- A view's scene (0x00069E10) ---

constexpr GuestAddr kDeviceTablePointer = 0x00251D7C;   // the table of devices: *(0x00251D7C) + 0x500 + index * 4
constexpr GuestAddr kScenesDrawn = 0x00251D40;          // a counter 0x00069E10 increments after each scene
// The fields of the object 0x00069E10 draws a scene for.
struct StageView {
    uint8_t unknown_0x00[4];
    GuestAddr target;          // +0x04: the object whose vtable slot 0x40 receives the scene
    uint8_t unknown_0x08[4];
    GuestAddr buffer;          // +0x0C: the address of the dword handed to that object
    uint8_t unknown_0x10[8];
    uint32_t device_index;     // +0x18: the device in the table
    uint32_t matrix_count;     // +0x1C: how many matrices follow
    uint8_t unknown_0x20[0x74 - 0x20];
    uint32_t viewport_x;       // +0x74
    uint8_t unknown_0x78[4];
    uint32_t viewport_z;       // +0x7C
};
static_assert(offsetof(StageView, target) == 4 && offsetof(StageView, buffer) == 0x0C &&
                  offsetof(StageView, device_index) == 0x18 && offsetof(StageView, matrix_count) == 0x1C &&
                  offsetof(StageView, viewport_x) == 0x74 && offsetof(StageView, viewport_z) == 0x7C,
              "0x00069E10");
// 0x00069E10 (thiscall, RET 8; the first stack argument is never read): sets the device up for a scene, loads each of
// the `matrix_count` matrices at `matrices` (64 bytes apart) as its transform 11, 12, ..., hands the target the
// buffer, counts the scene and ends the device's scene. Returns the device's EAX: the failed first call's when it is
// negative, else the last call's. Every call is a virtual call of the device, so it is lockstep-only.
uint32_t draw_view_scene(StageView* self, uint32_t unused, GuestAddr matrices);

// --- Small functions of the file ---

// 0x000694A0 (thiscall, RET 4): the table's float `index`, or 0.0 for an index of 94 or more. Returned in ST0.
struct FloatTable {
    GuestPtr<float> values;   // +0x00
};
float float_table_value(const FloatTable* self, uint32_t index);
// 0x0006A960 (thiscall, RET 4): the dword at +4 = value.
void set_dword_at_04(uint8_t* object, uint32_t value);
// 0x0006AD20 (stdcall RET 4, a thiscall that never reads ECX): four floats clamped to [0, 1] (0x0014C870 then
// 0x0014C850), each times 255 and rounded (0x0014C690), packed first float in the top byte.
uint32_t pack_unit_colour4(const float* colour);
// 0x0006AE30: the same for three floats, the first in bits 16-23.
uint32_t pack_unit_colour3(const float* colour);

}  // namespace game::stage
