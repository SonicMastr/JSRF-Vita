// The call engine's system on the Vita (platform.h): event flags to sleep on, as the renderer's ring has
// (gxm/wake_vita.h), the device thread through the port's Win32 shim with the table's device role, and the host's log.
#include "platform.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <windows.h>

#include <jet2_platform.h>

#include <string>

#include "../gxm/wake_vita.h"
#include "host.h"

namespace jet2::calls {
namespace {

class VitaPlatform final : public Platform {
public:
    std::unique_ptr<gxm::WakeSignal> make_wake_signal(const char* name) override {
        auto wake = std::make_unique<gxm::SemaWake>();
        std::string err;
        if (wake->create(name, err)) return wake;
        HostLog("calls: %s", err.c_str());
        return nullptr;
    }

    bool start_thread(void (*entry)(void*), void* argument) override {
        entry_ = entry;
        argument_ = argument;
        // The device role gives the core, the priority and the stack (spec M30-D11); the role is named to the shim as
        // device/verify_thread.cpp does.
        jet2::set_next_thread_role(jet2::Role::Device);
        thread_ = CreateThread(nullptr, 0, &VitaPlatform::run, this, 0, nullptr);
        return thread_ != nullptr;
    }

    void join_thread() override {
        if (!thread_) return;
        WaitForSingleObject(thread_, INFINITE);
        CloseHandle(thread_);
        thread_ = nullptr;
    }

    // SceKernelThreadInfo's pStack and stackSize (System_Internals_Guide.md, lines 6431 to 6457, and
    // sceKernelGetThreadInfo, line 5946; VitaSDK's header calls the first `stack`): the lowest address and the size of
    // the calling thread's stack, as gxm/gpu_gxm_vita.cpp reads them.
    StackBounds current_stack() override {
        SceKernelThreadInfo info{};
        info.size = sizeof info;
        const int result = sceKernelGetThreadInfo(sceKernelGetThreadId(), &info);
        if (result < 0) {
            HostLog("calls: sceKernelGetThreadInfo: 0x%08X: no call is taken for the game thread's", result);
            return {0, 0};
        }
        return {reinterpret_cast<uintptr_t>(info.stack), static_cast<size_t>(info.stackSize)};
    }

    bool fourth_core() override { return jet2::cpu3_usable(); }

    // The FPSCR holds the rounding and flush-to-zero modes: the device thread computes with the game thread's, which is
    // where Jet2 itself runs its device layer.
    uint32_t float_control() override {
        uint32_t value;
        __asm__ volatile("vmrs %0, fpscr" : "=r"(value));
        return value;
    }
    void set_float_control(uint32_t value) override { __asm__ volatile("vmsr fpscr, %0" : : "r"(value)); }

    uint64_t now_us() override { return sceKernelGetProcessTimeWide(); }   // System_Internals_Guide.md, line 5928
    void log(const char* line) override { HostLog("%s", line); }

private:
    static DWORD WINAPI run(void* self) {
        const VitaPlatform& platform = *static_cast<const VitaPlatform*>(self);
        platform.entry_(platform.argument_);
        return 0;
    }

    void (*entry_)(void*) = nullptr;
    void* argument_ = nullptr;
    HANDLE thread_ = nullptr;
};

}  // namespace

Platform& vita_platform() {
    static VitaPlatform platform;
    return platform;
}

}  // namespace jet2::calls
