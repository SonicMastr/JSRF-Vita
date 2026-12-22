// Kernel objects and the handle table behind Win32's HANDLEs.
//
// One lock (sync_lock) guards all synchronisation state: which object is signalled, who waits for it, which thread is
// suspended and its queued APCs. Every section under it is short, and blocking is always on a thread's own park
// semaphore, never while holding the lock.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <vector>

#include "os.h"

namespace jet2 {

struct ThreadObject;
struct WaitNode;

enum class Kind : uint8_t { Event, Semaphore, Mutex, Thread, Timer, File, Find };

struct Object {
    explicit Object(Kind object_kind) : kind(object_kind) {}
    virtual ~Object() = default;

    const Kind kind;
    std::atomic<int> refs{1};
    std::vector<WaitNode*> waiters;  // under sync_lock

    // All of these are called under sync_lock.
    virtual bool waitable() const { return true; }
    virtual bool signaled_for(const ThreadObject& thread) const = 0;
    // A wait by this thread succeeded: take what the object gives (auto reset, one count, ownership).
    virtual void consume(ThreadObject&) {}
    // Set by consume when a mutex's owner had ended without releasing it.
    virtual bool abandoned() const { return false; }
    // When the object may become signalled by itself (a timer); os::kForever otherwise.
    virtual uint64_t next_change_us() const { return os::kForever; }
};

void retain(Object* object);
void release(Object* object);

os::Mutex* sync_mutex();

// Holds sync_lock for a scope; unlock/lock open and close it around blocking.
class SyncGuard {
public:
    SyncGuard() { lock(); }
    ~SyncGuard() {
        if (held_) unlock();
    }
    SyncGuard(const SyncGuard&) = delete;
    SyncGuard& operator=(const SyncGuard&) = delete;
    void lock() {
        os::mutex_lock(sync_mutex());
        held_ = true;
    }
    void unlock() {
        held_ = false;
        os::mutex_unlock(sync_mutex());
    }

private:
    bool held_ = false;
};

// Gives the object a handle, which takes over the caller's reference.
HANDLE open_handle(Object* object);
// The object a handle names, with a reference added; nullptr for a handle that is not open. The pseudo-handles
// GetCurrentThread() and GetCurrentProcess() are accepted (the process has no object).
Object* ref_handle(HANDLE handle);
bool close_handle(HANDLE handle);
// Calls visit for every open handle's object, under the handle table's lock.
void for_each_object(void (*visit)(Object& object, void* context), void* context);

// A reference held for a scope.
template <class T>
class Ref {
public:
    Ref() = default;
    explicit Ref(T* object) : object_(object) {}
    Ref(Ref&& other) noexcept : object_(other.object_) { other.object_ = nullptr; }
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (object_) release(object_);
    }
    T* get() const { return object_; }
    T* operator->() const { return object_; }
    T& operator*() const { return *object_; }
    explicit operator bool() const { return object_ != nullptr; }

private:
    T* object_ = nullptr;
};

// The handle's object if it is of this kind; otherwise an empty Ref and ERROR_INVALID_HANDLE.
template <class T>
Ref<T> handle_as(HANDLE handle, Kind kind) {
    Object* object = ref_handle(handle);
    if (object && object->kind != kind) {
        release(object);
        object = nullptr;
    }
    if (!object) SetLastError(ERROR_INVALID_HANDLE);
    return Ref<T>(static_cast<T*>(object));
}

}  // namespace jet2
