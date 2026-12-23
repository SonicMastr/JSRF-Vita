#include "wake_vita.h"

#include <psp2/kernel/threadmgr.h>

#include <cstdio>

#include "errors.h"

namespace jet2::gxm {
namespace {

constexpr unsigned int kPosted = 1;

}  // namespace

SemaWake::~SemaWake() {
    if (flag_ >= 0) note_result("sceKernelDeleteEventFlag", sceKernelDeleteEventFlag(flag_));
}

bool SemaWake::create(const char* name, std::string& err) {
    flag_ = sceKernelCreateEventFlag(name, SCE_EVENT_WAITMULTIPLE, 0, nullptr);
    if (flag_ >= 0) return true;
    char text[96];
    std::snprintf(text, sizeof text, "sceKernelCreateEventFlag: 0x%08X", static_cast<unsigned>(flag_));
    err = text;
    return false;
}

// Setting a bit that is set already is no error. A semaphore of one count failed there with SCE_KERNEL_ERROR_SEMA_OVF,
// and the system printed a "Syscall Critical Usage Error" for each such call (6,010 in a run on the devkit).
void SemaWake::post() { note_result("sceKernelSetEventFlag", sceKernelSetEventFlag(flag_, kPosted)); }

void SemaWake::wait() {
    note_result("sceKernelWaitEventFlag",
                sceKernelWaitEventFlag(flag_, kPosted, SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR_PAT, nullptr, nullptr));
}

}  // namespace jet2::gxm
