#include "present_vita.h"

#include <psp2/display.h>

#include "gxm_calls.h"
#include "present.h"

namespace jet2::gxm {

void flip_display(const void* data) {
    const DisplayEntry& entry = *static_cast<const DisplayEntry*>(data);
    SceDisplayFrameBuf frame{};
    frame.size = sizeof frame;
    frame.base = entry.pixels;
    frame.pitch = kDisplayWidth;   // pixels
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = kDisplayWidth;
    frame.height = kDisplayHeight;
    // With vsync the flip is at the next vertical blank and the old buffer stays in use until then, so wait for it:
    // that paces the queue to 60 Hz. Without it, the flip is at once (Graphics guide 7.2).
    (void)sceDisplaySetFrameBuf(&frame,
                                entry.vsync ? SCE_DISPLAY_SETBUF_NEXTFRAME : SCE_DISPLAY_SETBUF_IMMEDIATE);
    if (entry.vsync) (void)sceDisplayWaitSetFrameBuf();
}

}  // namespace jet2::gxm
