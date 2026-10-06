// 0x0006EA40: turns a part table's offsets into guest addresses. It is outside S1 (the loaders at 0x00027DC0-0x00037820
// and 0x0006A364 call it too), and title_parse needs it.
#include "game/global.h"
#include "media/media.h"

namespace game::media {

// The count byte is read before the parts offset is relocated (MOV BL,[ECX+1]) for the first test, and again after
// every part (MOVZX ESI,byte ptr [ECX+1]), so the loop re-reads it. Each part's +4 is relocated, then +8 and +0xC are
// both read before either is written back; the parts' first dwords are not offsets.
void relocate_parts(PartTableHeader* header) {
    const xmem::GuestAddr base = xmem::guest(header);
    header->parts += base;
    for (uint32_t i = 0; i < header->part_count; ++i) {
        Part& part = global<Part>(header->parts + i * uint32_t(sizeof(Part)));
        part.offsets[0] += base;
        const uint32_t second = part.offsets[1];
        const uint32_t third = part.offsets[2];
        part.offsets[1] = second + base;
        part.offsets[2] = third + base;
    }
}

}  // namespace game::media
