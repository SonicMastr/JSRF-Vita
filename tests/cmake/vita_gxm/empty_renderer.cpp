// The first translation unit under test (plan Task 25, step 1): an empty renderer that includes the SDK headers the M17
// Vita core includes and uses a few names from them, compiled against the shim. It calls no libgxm function, so a
// run of it must record nothing. Task 26 replaces this file in CMakeLists.txt's GXM_RENDERER_SOURCES with the real
// device code (libs/rhi/src/gxm/m17/vita/device_vita.cpp), and the tests then drive that.
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include "empty_renderer.h"

namespace {
// Values the core's design depends on, checked at compile time against the SDK's spelling of them: the init flag
// (spec M17-D13), the contiguous and CDRAM block types (M17-D3), and the display pixel format and size (M17-D13).
static_assert(SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2 == 0x00020000u, "spec M17-D13/D14 init flag");
static_assert(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW == 0x09408060, "CDRAM block type");
static_assert(SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW == 0x0D808060, "uncached contiguous block type");
static_assert(SCE_DISPLAY_PIXELFORMAT_A8B8G8R8 == 0, "display pixel format");
}  // namespace

namespace empty_renderer {

unsigned display_buffer_bytes() {
    SceDisplayFrameBuf frame{};
    frame.size = sizeof(frame);
    frame.width = 960;
    frame.height = 544;
    frame.pitch = 960;
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    return frame.pitch * frame.height * 4;
}

}  // namespace empty_renderer
