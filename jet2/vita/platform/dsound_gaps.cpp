// The DirectSound calls libs/xdsound does not define under the game's name (XDK/DSound/dsapi.cpp).
#include <cstdint>

#include <xdsound/xdsound.h>

namespace {
constexpr int32_t kDsOk = 0;
}

extern "C" {

// 0x0019E523: selects the full HRTF table. xdsound has it as dsound__FUN_0019E523, which does nothing: its mixer
// does its own 3D (libs/xdsound/src/spatial.cpp).
void DirectSoundUseFullHRTF(void) {
    xdsound::dsound__FUN_0019E523();
}

// 0x0019E4BC: returns DS_OK.
int32_t IDirectSound_SetCooperativeLevel(void *, void *, uint32_t) {
    return kDsOk;
}

// 0x0019E4C1: returns DS_OK.
int32_t IDirectSound_Compact(void *) {
    return kDsOk;
}

// 0x0019E4F2: returns DS_OK. A buffer's memory is read in place, so there is nothing to hand back.
int32_t IDirectSoundBuffer_Unlock(void *, void *, uint32_t, void *, uint32_t) {
    return kDsOk;
}

}  // extern "C"
