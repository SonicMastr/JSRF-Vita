// The stage's visibility class (stage.h): which block holds a point, the mask of the blocks it makes visible, and
// the test of the mask. None of it calls guest code: the volume test is a decompiled function (media::point_in_volume),
// so the stage's records cannot change under a loop and are read as plain C++.
#include <cstring>

#include "media/media.h"
#include "stage/stage.h"

namespace game::stage {
namespace {

// Whether the block holds `point`: the point is inside the block's own volume and inside one of its parts' volumes
// (0x0006A970's and 0x0006AAA0's two tests; a block with no parts holds nothing). media::point_in_volume is
// 0x0004A6F0, cdecl (point, volume), which the originals call once per volume, own volume first.
bool block_holds(const StageBlock& block, const Vector3* point) {
    if (media::point_in_volume(point, &block.volume) == 0) return false;
    const draw::Volume* parts = xmem::host<draw::Volume>(block.parts);
    for (uint32_t part = 0; part < block.part_count; ++part) {   // ADD EBP,0x90 a step; CMP EBX,ECX; JB
        if (media::point_in_volume(point, &parts[part]) != 0) return true;
    }
    return false;
}

}  // namespace

// 0x0006AC10..0x0006AC3B. TEST EAX,EAX; JL: a negative index is 0. SAR then picks the dword, SHL EDX,CL the bit.
uint32_t is_block_visible(const Visibility* self, int32_t index) {
    if (index < 0) return 0;
    const uint32_t bit = 1u << (uint32_t(index) & 31);
    uint32_t word;
    // The dword at +8 + (index >> 5) * 4, read as bytes: an index past 255 reads beyond the eight mask dwords.
    std::memcpy(&word, reinterpret_cast<const uint8_t*>(self) + offsetof(Visibility, mask) + (index >> 5) * 4,
                sizeof word);
    return (word & bit) != 0 ? 1 : 0;
}

// 0x0006AAA0..0x0006ABFF.
int32_t find_block_at(const Visibility* self, const Vector3* point, int32_t hint) {
    if (!self->stage) return -1;   // 0x0006AAA9: TEST EAX,EAX; JE
    const StageBlocks& stage = *self->stage;
    // 0x0006AAB5..0x0006AB45: the hint first, when it is a block (signed compares: JL, JGE).
    if (hint >= 0 && hint < stage.count && block_holds(stage.blocks[uint32_t(hint)], point)) return hint;
    // 0x0006AB4B..0x0006ABEF: then every block in order (the count unsigned: JBE, JB).
    for (uint32_t index = 0; index < uint32_t(stage.count); ++index) {
        if (block_holds(stage.blocks[index], point)) return int32_t(index);
    }
    return -1;   // 0x0006ABF2: OR EAX,-1
}

// 0x0006A970..0x0006AA91.
void update_visibility(Visibility* self, const Vector3* point) {
    std::memset(self->mask, 0, sizeof self->mask);   // 0x0006A97A: REP STOSD, 8 dwords from +8
    if (!self->stage) return;
    const StageBlocks& stage = *self->stage;
    for (uint32_t index = 0; index < uint32_t(stage.count); ++index) {
        const StageBlock& block = stage.blocks[index];
        if (!block_holds(block, point)) continue;
        // 0x0006AA37..0x0006AA8C: the first block that holds the point sets the bit of each block it links to. The
        // bit's dword is link >> 5 (SHR) at +8, with no bound; written as bytes like is_block_visible reads it.
        for (uint32_t link = 0; link < block.link_count; ++link) {
            const uint32_t id = block.links[link];
            uint8_t* word_address = reinterpret_cast<uint8_t*>(self) + offsetof(Visibility, mask) + (id >> 5) * 4;
            uint32_t word;
            std::memcpy(&word, word_address, sizeof word);
            word |= 1u << (id & 31);
            std::memcpy(word_address, &word, sizeof word);
        }
        return;
    }
}

}  // namespace game::stage
