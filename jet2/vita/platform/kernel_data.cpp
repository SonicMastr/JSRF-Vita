// The kernel data the decompiled XAPI references. An Xbox title reaches a kernel variable through its thunk slot, so
// XAPI declares most of them as pointers (`extern volatile ULONG *KeTickCount;`, datetime.c). Here each such symbol
// is that slot: a pointer to the storage xkrnl::Kernel keeps (libs/xkrnl/src/data_exports.cpp), so what the kernel
// updates later, such as KeTickCount, is seen without the library knowing about these symbols.
#include "kernel_data.h"

#include <cstdint>
#include <cstdio>

#include <xkrnl/kernel.h>

#include "unimplemented.h"

namespace {

// Ordinals: libs/xkrnl/src/exports.cpp.
constexpr uint32_t kExEventObjectType = 16;
constexpr uint32_t kHalDiskCachePartitionCount = 40;
constexpr uint32_t kKeTickCount = 156;
constexpr uint32_t kLaunchDataPage = 164;
constexpr uint32_t kPsThreadObjectType = 259;
constexpr uint32_t kXboxHDKey = 323;
constexpr uint32_t kXboxSignatureKey = 325;
constexpr uint32_t kXboxAlternateSignatureKeys = 354;
constexpr uint32_t kHalBootSMCVideoMode = 356;

constexpr uint32_t kSignatureKeyBytes = 16;

// Kernel variables JSRF's XBE does not import, so the library has no storage for them.
const uint32_t g_time_increment = 10000;   // 100 ns units per KeTickCount tick: our tick is 1 ms (ke_time.cpp)
// Only their addresses matter, as the types' identity (synch.c passes them to ObOpenObjectByName, a stop).
uint32_t g_mutant_type;
uint32_t g_semaphore_type;
uint32_t g_timer_type;

template <typename T>
T *kernel_storage(xkrnl::Kernel &kernel, uint32_t ordinal) {
    void *storage = kernel.data_export(ordinal);
    if (storage == nullptr) {
        char name[48];
        std::snprintf(name, sizeof name, "kernel data export %u", static_cast<unsigned>(ordinal));
        jet2_unimplemented(name);
    }
    return static_cast<T *>(storage);
}

}  // namespace

extern "C" {

// Each is declared as the unit named here declares it (with fixed-width types).
void *ExEventObjectType;                       // xapip.h POBJECT_TYPE
void *ExMutantObjectType = &g_mutant_type;
void *ExSemaphoreObjectType = &g_semaphore_type;
void *ExTimerObjectType = &g_timer_type;
void *PsThreadObjectType;                      // thread.c
uint32_t *HalBootSMCVideoMode;                 // xvalue.c
uint32_t *HalDiskCachePartitionCount;          // pathmisc.c
volatile uint32_t *KeTickCount;                // datetime.c
const uint32_t *KeTimeIncrement = &g_time_increment;   // thread.c
void **LaunchDataPage;                         // launch.c: the variable holding the page's address
uint8_t *XboxHDKey;                            // xcalcsig.c
uint8_t *XboxSignatureKey;                     // xcalcsig.c
// xcalcsig.c indexes this as 16 pointers. The retail code so reads other import slots instead of keys (the comment
// at its top), which cannot be reproduced here; entry i points at alternate key i. Only an alternate title id
// reaches it, which the game never passes (XCalculateSignatureBegin(0)).
uint8_t *XboxAlternateSignatureKeys[16];

}  // extern "C"

void jet2_bind_kernel_data(xkrnl::Kernel &kernel) {
    ExEventObjectType = kernel_storage<void>(kernel, kExEventObjectType);
    PsThreadObjectType = kernel_storage<void>(kernel, kPsThreadObjectType);
    HalBootSMCVideoMode = kernel_storage<uint32_t>(kernel, kHalBootSMCVideoMode);
    HalDiskCachePartitionCount = kernel_storage<uint32_t>(kernel, kHalDiskCachePartitionCount);
    KeTickCount = kernel_storage<volatile uint32_t>(kernel, kKeTickCount);
    LaunchDataPage = kernel_storage<void *>(kernel, kLaunchDataPage);
    XboxHDKey = kernel_storage<uint8_t>(kernel, kXboxHDKey);
    XboxSignatureKey = kernel_storage<uint8_t>(kernel, kXboxSignatureKey);
    uint8_t *alternate_keys = kernel_storage<uint8_t>(kernel, kXboxAlternateSignatureKeys);
    for (uint32_t i = 0; i < 16; ++i) XboxAlternateSignatureKeys[i] = alternate_keys + i * kSignatureKeyBytes;
}
