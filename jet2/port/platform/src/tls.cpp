// TlsAlloc and friends over one thread_local array. A slot's generation changes when it is freed, so a thread's old
// value never shows through a new owner of the slot.
#include <windows.h>

#include "kernel.h"

namespace {

constexpr DWORD kSlots = 64;  // TLS_MINIMUM_AVAILABLE

struct SlotState {
    bool used = false;
    uint32_t generation = 1;
};
SlotState g_slots[kSlots];  // under sync_lock

struct Value {
    uint32_t generation;
    void* value;
};
thread_local Value t_values[kSlots];

uint32_t generation_of(DWORD index) { return __atomic_load_n(&g_slots[index].generation, __ATOMIC_RELAXED); }

}  // namespace

extern "C" {

DWORD TlsAlloc(void) {
    jet2::SyncGuard guard;
    for (DWORD i = 0; i < kSlots; ++i) {
        if (g_slots[i].used) continue;
        g_slots[i].used = true;
        return i;
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return TLS_OUT_OF_INDEXES;
}

BOOL TlsFree(DWORD index) {
    jet2::SyncGuard guard;
    if (index >= kSlots || !g_slots[index].used) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    g_slots[index].used = false;
    __atomic_add_fetch(&g_slots[index].generation, 1, __ATOMIC_RELAXED);
    return TRUE;
}

void* TlsGetValue(DWORD index) {
    if (index >= kSlots) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return nullptr;
    }
    SetLastError(ERROR_SUCCESS);
    return t_values[index].generation == generation_of(index) ? t_values[index].value : nullptr;
}

BOOL TlsSetValue(DWORD index, void* value) {
    if (index >= kSlots) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    t_values[index] = {generation_of(index), value};
    return TRUE;
}

}  // extern "C"
