// The handle table and the last error.
#include <windows.h>

#include <vector>

#include "kernel.h"
#include "thread_object.h"

namespace jet2 {
namespace {

// Handles are (slot + 1) * 4, so none is 0, -1 or -2 (Windows keeps the low two bits clear too).
struct HandleTable {
    os::Mutex* mutex = os::mutex_create();
    std::vector<Object*> slots;
    std::vector<size_t> free;
};

HandleTable& table() {
    static HandleTable* t = new HandleTable;  // never destroyed: threads may still use it at exit
    return *t;
}

class TableGuard {
public:
    TableGuard() { os::mutex_lock(table().mutex); }
    ~TableGuard() { os::mutex_unlock(table().mutex); }
};

constexpr intptr_t kCurrentProcess = -1;
constexpr intptr_t kCurrentThread = -2;

bool slot_of(HANDLE handle, size_t* slot) {
    const uintptr_t value = reinterpret_cast<uintptr_t>(handle);
    if (value == 0 || value % 4 != 0) return false;
    *slot = value / 4 - 1;
    return true;
}

thread_local DWORD t_last_error = 0;

}  // namespace

os::Mutex* sync_mutex() {
    static os::Mutex* mutex = os::mutex_create();
    return mutex;
}

namespace {

// Through an integer, so that the atomics stay instructions under -fmax-type-align=1 (windows.h).
jet2_atomic_long* refs_of(Object* object) { return (jet2_atomic_long*)(uintptr_t)&object->refs; }

}  // namespace

void retain(Object* object) { __atomic_add_fetch(refs_of(object), 1, __ATOMIC_RELAXED); }

void release(Object* object) {
    if (__atomic_sub_fetch(refs_of(object), 1, __ATOMIC_ACQ_REL) == 0) delete object;
}

HANDLE open_handle(Object* object) {
    TableGuard guard;
    HandleTable& t = table();
    size_t slot;
    if (!t.free.empty()) {
        slot = t.free.back();
        t.free.pop_back();
        t.slots[slot] = object;
    } else {
        slot = t.slots.size();
        t.slots.push_back(object);
    }
    return reinterpret_cast<HANDLE>((slot + 1) * 4);
}

Object* ref_handle(HANDLE handle) {
    if (reinterpret_cast<intptr_t>(handle) == kCurrentThread) {
        ThreadObject& self = current_thread();
        retain(&self);
        return &self;
    }
    size_t slot;
    if (!slot_of(handle, &slot)) return nullptr;
    TableGuard guard;
    HandleTable& t = table();
    if (slot >= t.slots.size() || !t.slots[slot]) return nullptr;
    retain(t.slots[slot]);
    return t.slots[slot];
}

bool close_handle(HANDLE handle) {
    size_t slot;
    Object* object = nullptr;
    if (slot_of(handle, &slot)) {
        TableGuard guard;
        HandleTable& t = table();
        if (slot < t.slots.size() && t.slots[slot]) {
            object = t.slots[slot];
            t.slots[slot] = nullptr;
            t.free.push_back(slot);
        }
    }
    if (!object) return false;
    release(object);
    return true;
}

void for_each_object(void (*visit)(Object&, void*), void* context) {
    TableGuard guard;
    for (Object* object : table().slots)
        if (object) visit(*object, context);
}

}  // namespace jet2

extern "C" {

DWORD GetLastError(void) { return jet2::t_last_error; }
void SetLastError(DWORD error) { jet2::t_last_error = error; }

BOOL CloseHandle(HANDLE handle) {
    // Pseudo-handles need no closing.
    const intptr_t value = reinterpret_cast<intptr_t>(handle);
    if (value == jet2::kCurrentThread || value == jet2::kCurrentProcess) return TRUE;
    if (jet2::close_handle(handle)) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL DuplicateHandle(HANDLE, HANDLE source, HANDLE, HANDLE* target, DWORD, BOOL, DWORD options) {
    jet2::Object* object = jet2::ref_handle(source);
    if (!object) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (target)
        *target = jet2::open_handle(object);
    else
        jet2::release(object);
    if (options & DUPLICATE_CLOSE_SOURCE) CloseHandle(source);
    return TRUE;
}

HANDLE GetCurrentThread(void) { return reinterpret_cast<HANDLE>(jet2::kCurrentThread); }
HANDLE GetCurrentProcess(void) { return reinterpret_cast<HANDLE>(jet2::kCurrentProcess); }
DWORD GetCurrentProcessId(void) { return 1; }

}  // extern "C"
