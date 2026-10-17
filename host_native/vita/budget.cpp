#include "budget.h"
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#include <malloc.h>
#include <new>
#include <cstdlib>
#if defined(__vita__)
#include <unwind.h>
#include <psp2/power.h>
#endif
#include "log.h"

namespace host::native_host::vita {
namespace {
#if defined(__vita__)
_Unwind_Reason_Code allocation_frame(_Unwind_Context* context, void* data) {
    auto& count = *static_cast<unsigned*>(data);
    if (count == 24) return _URC_END_OF_STACK;
    log::write_crash("Vita allocation stack %u: PC 0x%08X", count++, unsigned(_Unwind_GetIP(context)));
    return _URC_NO_REASON;
}
#endif
void allocation_failed() {
    // The observed title failure threw bad_alloc and newlib abort obscured its call site. Query without
    // allocating and use the crash logger (no allocation or logger lock), then the process exit API (M15-D9).
    const auto heap = mallinfo();
    log::write_crash("Vita allocation failed: newlib heap %llu bytes obtained, %llu in use, %llu free; budget %u",
                    static_cast<unsigned long long>(heap.arena), static_cast<unsigned long long>(heap.uordblks),
                    static_cast<unsigned long long>(heap.fordblks), unsigned(kHeapBytes));
#if defined(__vita__)
    unsigned count = 0;
    _Unwind_Backtrace(&allocation_frame, &count);
#endif
    sceKernelExitProcess(1);
    std::abort(); // The SDK exit must not return; retain a fatal fallback if it does.
}
}
void install_allocation_failure_handler() { std::set_new_handler(&allocation_failed); }
void log_heap(const char* phase) {
    const auto heap = mallinfo();
    log::write(log::Level::Info, "Vita heap %s: newlib %llu bytes obtained, %llu in use, %llu free; budget %u", phase,
               static_cast<unsigned long long>(heap.arena), static_cast<unsigned long long>(heap.uordblks),
               static_cast<unsigned long long>(heap.fordblks), unsigned(kHeapBytes));
}
void log_free_memory(const char* phase) {
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof info;
    const int result = sceKernelGetFreeMemorySize(&info);
    if (result < 0) {
        log::write(log::Level::Warn, "Vita memory %s: query failed 0x%08X", phase, unsigned(result));
        return;
    }
    // Installed psp2/kernel/sysmem.h: free bytes for USER_RW, CDRAM_RW and MAIN_PHYCONT_*_RW blocks (M15-D4).
    log::write(log::Level::Info, "Vita memory %s: free user %d, CDRAM %d, contiguous %d bytes",
               phase, info.size_user, info.size_cdram, info.size_phycont);
#if defined(__vita__)
    // Installed psp2/power.h reports MHz. Record the actual clocks for M15's speed measurements;
    // do not change a device's clock configuration or assume a plugin left it at the default.
    log::write(log::Level::Info, "Vita clocks %s: ARM %d, bus %d, GPU %d, crossbar %d MHz",
               phase, scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
               scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency());
#endif
}
void log_exit_memory() {
    const auto heap = mallinfo();
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof info;
    if (sceKernelGetFreeMemorySize(&info) < 0) info = SceKernelFreeMemorySizeInfo{};
    log::write(log::Level::Info, "memory: heap arena %llu, in use %llu, free user %d, cdram %d, contiguous %d",
               static_cast<unsigned long long>(heap.arena), static_cast<unsigned long long>(heap.uordblks),
               info.size_user, info.size_cdram, info.size_phycont);
}
void raise_clocks() {
#if defined(__vita__)
    // Installed psp2/power.h: each setter takes MHz and returns a negative error code when refused. The GPU and its
    // crossbar run the frame's vertex and fragment jobs, which bound the frame rate (M16 GPU dive: ~49 ms vertex and
    // ~55 ms fragment per frame at the default 111 MHz); the ARM clock bounds the game thread.
    struct Setting {
        const char* name;
        int (*set)(int);
        int mhz;
    };
    const Setting settings[] = {{"ARM", scePowerSetArmClockFrequency, 444},
                                {"bus", scePowerSetBusClockFrequency, 222},
                                {"GPU", scePowerSetGpuClockFrequency, 222},
                                {"crossbar", scePowerSetGpuXbarClockFrequency, 166}};
    for (const Setting& s : settings) {
        const int result = s.set(s.mhz);
        if (result < 0)
            log::write(log::Level::Warn, "Vita clocks: setting %s to %d MHz failed 0x%08X", s.name, s.mhz,
                       unsigned(result));
    }
    // A setter may return success and leave the clock as it was (the devkit did for ARM 444 and GPU 222 before the
    // renderer, 2026-10-16), so the GPU clock is read back. The official way to a higher GPU clock is a power
    // configuration mode (SDK System guide, "Clock configuration modes"): C keeps WLAN with limited brightness, B
    // drops WLAN. The SDK headers available here carry no values for them; 0x10880 and 0x800 are the community's
    // values, so each attempt and its readback are logged, and an invalid value only returns an error.
    struct Mode {
        const char* name;
        int value;
    };
    constexpr Mode modes[] = {{"C", 0x00010880}, {"B", 0x00000800}};
    for (const Mode& m : modes) {
        if (scePowerGetGpuClockFrequency() >= 222) break;
        const int result = scePowerSetConfigurationMode(m.value);
        log::write(result < 0 ? log::Level::Warn : log::Level::Info,
                   "Vita clocks: configuration mode %s (0x%X) returned 0x%08X; GPU %d, crossbar %d MHz", m.name,
                   unsigned(m.value), unsigned(result), scePowerGetGpuClockFrequency(),
                   scePowerGetGpuXbarClockFrequency());
    }
#endif
}
}  // namespace host::native_host::vita

// Installed newlib libc.a, lib_a-sbrk.o, _init_vita_heap +0x22..0x30 reads this weak override before main (M15 note).
// Its unmodified 128 MiB default competes with the fully backed 161 MiB guest block.
extern "C" {
unsigned int _newlib_heap_size_user = host::native_host::vita::kHeapBytes;
// Vita runtime link variable, System Internals guide thread startup (M15-D5).
unsigned int sceUserMainThreadStackSize = host::native_host::vita::kMainStackBytes;
}
