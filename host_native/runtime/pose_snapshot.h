#pragma once
// Spec M19-D8 step 3: the poses. The update writes each animated model's output pose (0x0005DAB0 and 0x0005E480, through the model's
// output bone records) while the overlapped draw thread's model walker (0x0005E9B0, ours) reads it. A model's pose object P (the
// second argument of 0x0005E7B0 and 0x0005EC20, every caller's common callee) holds the output bone records at [P+4]: one 16-byte
// record a bone, in the order 0x0005DAB0 walks the bone tree (node, then its child at +0x64, then its sibling at +0x68), whose first
// word is flags and whose +4, +8 and +0xC name three arrays of per-bone slots (translation, rotation, scale; the update writes the slot
// it is given, the walker reads two). The census's 80 words are rotation slots.
//
// The game thread registers each model on its calls of those two functions (the wrappers below). At the post it copies, for every
// live registered model, the records and the three arrays' extents (from the lowest array pointer to the highest plus one stride)
// into one guest arena, and the walker's loads of a record and of its three array pointers go through pose_snapshot_rebase, which on
// the draw thread maps an address inside a copied block to its copy. Anything the draw reads through the rebased pointers (the
// interpolation helper 0x0005D3B0 and the vector lerp 0x0014C8B0 are handed them) reads the pose as it stood when the update ended.
// A model whose extents look wrong (a bone count past 256, an array block past 64 KB, unreadable memory) is not copied and is read live.
#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// The two entries every pose writer passes through, stack arguments: [esp+4] the bone tree's root, [esp+8] the pose object P.
constexpr uint32_t kPoseEntries[] = {0x0005E7B0, 0x0005EC20};

// Wraps the entries' slots (keeping what they held). False, with the error text, when the translation has no slot at one.
bool install_pose_snapshot(std::string& error, const uint32_t* entries = kPoseEntries,
                           size_t count = sizeof kPoseEntries / sizeof kPoseEntries[0]);
// On the game thread with the draw idle (the post): copies every live registered model's records and arrays.
void pose_snapshot_post();
struct PoseSnapshotCounts {
    uint64_t posts = 0, models = 0, refused = 0, bytes = 0, registered = 0;
};
PoseSnapshotCounts pose_snapshot_counts();
// Whether the install made its arena (the copies are on).
bool pose_snapshot_installed();
// Stops the copies for the rest of the run (an error in them): the wrappers stay, doing nothing, and the arena stays allocated.
void pose_snapshot_disable();
void clear_pose_snapshot();

// True once a post made copies; false otherwise, so the walker's rebase costs one load then.
extern bool g_pose_snapshot_active;
struct PoseHit {
    uint32_t original, size, copy;
};
extern PoseHit g_pose_hit[4];   // the block each role last found (the walker asks one model's blocks in turn)
extern uint32_t g_pose_low, g_pose_span;   // the copied blocks' span (low, high - low)
uint32_t pose_snapshot_rebase_copy(uint32_t address);
uint32_t pose_snapshot_rebase_copy_draw(uint32_t address, uint32_t role);   // (without the thread test)
// On the draw thread, past the snapshot gate: the copy of the address, no thread test (the model walker tests once a walk).
// `role` (0 the bone record, 1 translation, 2 rotation, 3 scale) picks the block that call last found: a walk asks the same four
// blocks of one model in turn.
inline uint32_t pose_snapshot_rebase_draw(uint32_t address, uint32_t role = 0) {
    if (!g_pose_snapshot_active || address - g_pose_low >= g_pose_span) return address;
    const PoseHit& hit = g_pose_hit[role & 3];
    const uint32_t offset = address - hit.original;
    return offset < hit.size ? hit.copy + offset : pose_snapshot_rebase_copy_draw(address, role);   // the last block again, or a search
}
// On the draw thread: the copy of the address, when it lies in a copied block; else the address.
inline uint32_t pose_snapshot_rebase(uint32_t address) {
    // Most addresses lie outside the blocks' span: one subtraction and compare, no call.
    return g_pose_snapshot_active && address - g_pose_low < g_pose_span ? pose_snapshot_rebase_copy(address) : address;
}

}  // namespace native
