// Spec M24-D1, the delta snapshot: a snapshot packet carries only the blocks of the guarded bytes that differ from the
// bytes the back holds (seventeen 64-byte blocks and the 8-byte tail), and the back patches its copy with them.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "xd3d8_back/snapshot_delta.h"

using namespace xd3d8::detail;

TEST_CASE("M24-D1: snapshot_changed_blocks names each 64-byte block and the tail that differ") {
    std::vector<uint8_t> before(kSnapshotBytes, 0x5A), after = before;
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == 0);
    after[0] ^= 1;
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == 1u);
    after[63] ^= 1;   // still block 0
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == 1u);
    after[64] ^= 1;
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == 3u);
    after = before;
    after[16 * 64 + 63] ^= 1;   // the last whole block
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == (1u << 16));
    after = before;
    after[17 * 64] ^= 1;   // the tail's first byte
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == (1u << 17));
    after[kSnapshotBytes - 1] ^= 1;
    CHECK(snapshot_changed_blocks(before.data(), after.data()) == (1u << 17));
}

TEST_CASE("M24-D1: packed blocks applied to the old bytes give the new ones") {
    std::vector<uint8_t> before(kSnapshotBytes), after(kSnapshotBytes);
    for (size_t i = 0; i < kSnapshotBytes; ++i) before[i] = uint8_t(i * 7 + 3);
    after = before;
    after[5] = 0xEE;                 // block 0
    after[9 * 64 + 40] = 0x11;       // block 9
    after[kSnapshotBytes - 2] = 0;   // the tail
    const uint32_t blocks = snapshot_changed_blocks(before.data(), after.data());
    CHECK(blocks == (1u | (1u << 9) | (1u << 17)));
    CHECK(snapshot_packed_bytes(blocks) == 64 + 64 + 8);

    std::vector<uint8_t> packed(kSnapshotBytes);
    CHECK(pack_snapshot_blocks(after.data(), blocks, packed.data()) == 64 + 64 + 8);
    std::vector<uint8_t> patched = before;
    apply_snapshot_blocks(patched.data(), blocks, packed.data());
    CHECK(patched == after);

    // Every block: the whole snapshot, in order.
    CHECK(snapshot_packed_bytes(kAllSnapshotBlocks) == kSnapshotBytes);
    CHECK(pack_snapshot_blocks(after.data(), kAllSnapshotBlocks, packed.data()) == kSnapshotBytes);
    CHECK(std::memcmp(packed.data(), after.data(), kSnapshotBytes) == 0);
    std::vector<uint8_t> zero(kSnapshotBytes, 0);
    apply_snapshot_blocks(zero.data(), kAllSnapshotBlocks, packed.data());
    CHECK(zero == after);

    // No block: nothing written, nothing changed.
    CHECK(pack_snapshot_blocks(after.data(), 0, packed.data()) == 0);
    patched = before;
    apply_snapshot_blocks(patched.data(), 0, packed.data());
    CHECK(patched == before);
}
