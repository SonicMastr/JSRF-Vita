// Spec M24-D1, the delta snapshot (snapshot_delta.h).
#include "xd3d8_back/snapshot_delta.h"

#include <cstring>

namespace xd3d8::detail {
namespace {

size_t block_offset(uint32_t block) { return block * kSnapshotBlockBytes; }
size_t block_size(uint32_t block) { return block + 1 < kSnapshotBlocks ? kSnapshotBlockBytes : 8; }

}  // namespace

uint32_t snapshot_changed_blocks(const uint8_t* before, const uint8_t* after) {
    uint32_t blocks = 0;
    for (uint32_t block = 0; block < kSnapshotBlocks; ++block)
        if (std::memcmp(before + block_offset(block), after + block_offset(block), block_size(block)) != 0)
            blocks |= 1u << block;
    return blocks;
}

size_t snapshot_packed_bytes(uint32_t blocks) {
    size_t bytes = 0;
    for (uint32_t block = 0; block < kSnapshotBlocks; ++block)
        if (blocks & (1u << block)) bytes += block_size(block);
    return bytes;
}

size_t pack_snapshot_blocks(const uint8_t* bytes, uint32_t blocks, uint8_t* out) {
    size_t written = 0;
    for (uint32_t block = 0; block < kSnapshotBlocks; ++block) {
        if (!(blocks & (1u << block))) continue;
        std::memcpy(out + written, bytes + block_offset(block), block_size(block));
        written += block_size(block);
    }
    return written;
}

void apply_snapshot_blocks(uint8_t* bytes, uint32_t blocks, const uint8_t* packed) {
    for (uint32_t block = 0; block < kSnapshotBlocks; ++block) {
        if (!(blocks & (1u << block))) continue;
        std::memcpy(bytes + block_offset(block), packed, block_size(block));
        packed += block_size(block);
    }
}

}  // namespace xd3d8::detail
