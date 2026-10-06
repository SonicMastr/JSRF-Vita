// The media loader's logo handlers (type 22): begin 0x00039740, is_loaded 0x00039760 and get 0x00039770. The load step
// 0x00039850 loads A:\Media\Title\Logo?.dat (by language). The logo is loaded when logo_parts_loaded reaches 2; each
// handler tests it with CMP [ECX+0x17E8],2, an unsigned compare (the carry flag: SBB, JB).
#include <cstddef>

#include "game/global.h"
#include "media/media.h"

namespace game::media {

// 0x00039740: SBB EAX,EAX; AND EAX,-2; ADD EAX,2 is 0 when fewer than 2 parts are loaded, else 2 (the load step's
// done state). Returns 1.
uint32_t logo_begin(Loader* self, uint32_t /*unused*/) {
    self->logo_state = self->logo_parts_loaded < 2 ? 0 : 2;
    return 1;
}

// 0x00039760: SBB EAX,EAX; INC EAX.
uint32_t logo_is_loaded(Loader* self, uint32_t /*unused*/) {
    return self->logo_parts_loaded < 2 ? 0 : 1;
}

// 0x00039770: MOV EAX,[ECX + index*4 + 0x17E0], with no bounds check; the address wraps in 32 bits.
uint32_t logo_get(Loader* self, uint32_t index, uint32_t /*unused2*/, uint32_t /*unused3*/) {
    if (self->logo_parts_loaded < 2) return 0;
    return global<uint32_t>(xmem::guest(self) + uint32_t(offsetof(Loader, logo_parts)) + index * 4);
}

}  // namespace game::media
