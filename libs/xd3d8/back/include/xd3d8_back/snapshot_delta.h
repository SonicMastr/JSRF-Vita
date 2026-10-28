#pragma once
// Spec M24-D1, the delta snapshot. A snapshot packet used to carry all kSnapshotBytes guarded bytes at every new
// generation (about 180 a frame on the title, 202 KiB: the M24-D0 census). A generation usually changes a few slots, so
// the packet now carries only the blocks that differ from the bytes the back holds, and the back patches its copy. The
// bytes are split into seventeen 64-byte blocks and the 8-byte tail (1,096 = 17 x 64 + 8), one bit each, in order.
#include <cstddef>
#include <cstdint>

#include "xd3d8_back/render_state_ids.h"

namespace xd3d8::detail {

constexpr size_t kSnapshotBlockBytes = 64;
constexpr uint32_t kSnapshotBlocks = 18;   // 17 whole blocks and the tail
constexpr uint32_t kAllSnapshotBlocks = (1u << kSnapshotBlocks) - 1;
static_assert(kSnapshotBytes == (kSnapshotBlocks - 1) * kSnapshotBlockBytes + 8, "17 blocks of 64 bytes and an 8-byte tail");

// The blocks (one bit each) in which two kSnapshotBytes buffers differ.
uint32_t snapshot_changed_blocks(const uint8_t* before, const uint8_t* after);
// The bytes the blocks of `blocks` take packed: 64 for each whole block, 8 for the tail.
size_t snapshot_packed_bytes(uint32_t blocks);
// Copies the blocks of `blocks` from `bytes` (kSnapshotBytes) to `out`, in block order; returns the bytes written.
size_t pack_snapshot_blocks(const uint8_t* bytes, uint32_t blocks, uint8_t* out);
// Writes the packed blocks of `blocks` back into `bytes` (kSnapshotBytes), each at its place.
void apply_snapshot_blocks(uint8_t* bytes, uint32_t blocks, const uint8_t* packed);

}  // namespace xd3d8::detail
