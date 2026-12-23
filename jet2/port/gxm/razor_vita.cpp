#include "razor_vita.h"

#include <psp2/razor_capture.h>
#include <psp2/sysmodule.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include "errors.h"
#include "host.h"

namespace jet2::gxm {
namespace {

std::string g_file;   // empty: no capture was asked for, or the module did not load
uint32_t g_frame = 1200;

}  // namespace

void load_razor_capture() {
    const char* file = std::getenv("JET2_RAZOR_GPU");
    if (file == nullptr || *file == 0) return;
    if (const char* frame = std::getenv("JET2_RAZOR_FRAME")) g_frame = std::strtoul(frame, nullptr, 10);
    if (!note_result("sceSysmoduleLoadModule(RAZOR_CAPTURE)", sceSysmoduleLoadModule(SCE_SYSMODULE_RAZOR_CAPTURE)))
        return;
    g_file = file;
    HostLog("razor: frame %u will be captured to %s", g_frame, g_file.c_str());
}

void razor_presented(uint32_t frame) {
    if (g_file.empty() || frame + 1 != g_frame) return;
    sceRazorGpuCaptureSetTriggerNextFrame(g_file.c_str());
    HostLog("razor: capture of frame %u asked for", g_frame);
}

}  // namespace jet2::gxm
