#include "wake_vita.h"

#include <psp2/kernel/error.h>
#include <psp2/kernel/threadmgr.h>

#include <cstdio>

#include "errors.h"

namespace jet2::gxm {

SemaWake::~SemaWake() {
    if (sema_ >= 0) note_result("sceKernelDeleteSema", sceKernelDeleteSema(sema_));
}

bool SemaWake::create(const char* name, std::string& err) {
    sema_ = sceKernelCreateSema(name, 0, 0, 1, nullptr);
    if (sema_ >= 0) return true;
    char text[96];
    std::snprintf(text, sizeof text, "sceKernelCreateSema: 0x%08X", static_cast<unsigned>(sema_));
    err = text;
    return false;
}

// At the maximum count already, the signal fails with SCE_KERNEL_ERROR_SEMA_OVF and the waiter wakes anyway (wake.h).
void SemaWake::post() {
    const int result = sceKernelSignalSema(sema_, 1);
    if (result != static_cast<int>(SCE_KERNEL_ERROR_SEMA_OVF)) note_result("sceKernelSignalSema", result);
}

void SemaWake::wait() { note_result("sceKernelWaitSema", sceKernelWaitSema(sema_, 1, nullptr)); }

}  // namespace jet2::gxm
