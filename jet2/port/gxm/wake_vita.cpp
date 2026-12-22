#include "wake_vita.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <cstdio>

namespace jet2::gxm {

SemaWake::~SemaWake() {
    if (sema_ >= 0) (void)sceKernelDeleteSema(sema_);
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
void SemaWake::post() { (void)sceKernelSignalSema(sema_, 1); }

void SemaWake::wait() {
    const uint32_t start = sceKernelGetProcessTimeLow();
    (void)sceKernelWaitSema(sema_, 1, nullptr);
    waited_us_ += sceKernelGetProcessTimeLow() - start;   // unsigned: a wrap of the low word subtracts out
}

}  // namespace jet2::gxm
