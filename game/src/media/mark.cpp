// The media loader's graffiti mark texture handlers (type 24): begin 0x00038DA0, is_loaded 0x00038DC0, get 0x00038DD0
// and release 0x00038E90. The load step 0x00038DF0 loads A:\Media\Mark\TEX\grf_0_NN.grf (name mark_index of the 175 at
// 0x001EF988) into mark_file.
#include "media/media.h"
#include "xapi/virtual_memory.h"

namespace game::media {

// 0x00038DA0: the state and the loaded flag are cleared (XOR EAX,EAX), then the index stored. Returns 1.
uint32_t mark_begin(Loader* self, uint32_t index) {
    self->mark_state = 0;
    self->mark_loaded = 0;
    self->mark_index = index;
    return 1;
}

// 0x00038DC0: MOV EAX,[ECX+0x1878]; RET 4.
uint32_t mark_is_loaded(Loader* self, uint32_t /*unused*/) {
    return self->mark_loaded;
}

// 0x00038DD0: LEA EAX,[ECX+0x1874] once loaded.
xmem::GuestAddr mark_get(Loader* self, uint32_t /*unused1*/, uint32_t /*unused2*/, uint32_t /*unused3*/) {
    if (self->mark_loaded == 0) return 0;
    return xmem::guest(&self->mark_file);
}

// 0x00038E90. The file's address is read before the flag is cleared, and VirtualFree (0x00145A5D) is the last call, so
// its result is the original's EAX. mark_file keeps the freed address.
uint32_t mark_release(Loader* self, uint32_t /*unused*/) {
    const xmem::GuestAddr file = self->mark_file;
    self->mark_loaded = 0;
    return xapi::virtual_free(file, 0, xapi::kMemRelease);
}

}  // namespace game::media
