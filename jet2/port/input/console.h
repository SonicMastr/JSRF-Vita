// Which console the port runs on. A PlayStation TV is played with up to four wireless controllers, whose sticks press
// in and which rumble; it has no touchpads. A Vita has its own buttons and the rear touchpad.
#pragma once
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#endif

namespace jet2 {

inline int g_model = 0;   // a SceKernelModel once it is asked for (SDL's SDL_IsTV knows no Vita); a test sets it

inline bool on_tv() {
#ifdef __vita__
    static_assert(SCE_KERNEL_MODEL_VITATV == 0x20000);
    if (!g_model) g_model = sceKernelGetModel();
#endif
    return g_model == 0x20000;
}

}  // namespace jet2
