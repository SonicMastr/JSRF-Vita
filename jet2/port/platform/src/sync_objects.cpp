// Events, semaphores, mutexes and waitable timers.
#include "sync_objects.h"

#include "wait.h"

namespace jet2 {
namespace {

struct Event : Object {
    Event(bool manual_reset, bool initially) : Object(Kind::Event), manual(manual_reset), set(initially) {}
    bool signaled_for(const ThreadObject&) const override { return set; }
    void consume(ThreadObject&) override {
        if (!manual) set = false;
    }
    const bool manual;
    bool set;
};

struct Semaphore : Object {
    Semaphore(LONG initial, LONG maximum) : Object(Kind::Semaphore), count(initial), max(maximum) {}
    bool signaled_for(const ThreadObject&) const override { return count > 0; }
    void consume(ThreadObject&) override { --count; }
    LONG count;
    const LONG max;
};

struct Mutex : Object {
    Mutex() : Object(Kind::Mutex) {}
    bool signaled_for(const ThreadObject& thread) const override { return owner == 0 || owner == thread.id; }
    void consume(ThreadObject& thread) override {
        was_abandoned = left_abandoned;
        left_abandoned = false;
        owner = thread.id;
        ++depth;
    }
    bool abandoned() const override { return was_abandoned; }
    DWORD owner = 0;
    unsigned depth = 0;
    bool left_abandoned = false;  // the last owner ended without releasing it
    bool was_abandoned = false;   // answer for the wait that just took it
};

struct Timer : Object {
    explicit Timer(bool manual_reset) : Object(Kind::Timer), manual(manual_reset) {}
    bool signaled_for(const ThreadObject&) const override { return os::monotonic_us() >= due; }
    void consume(ThreadObject&) override {
        if (manual) return;
        due = period ? due + period : os::kForever;
    }
    uint64_t next_change_us() const override { return signaled_now() ? os::kForever : due; }
    bool signaled_now() const { return os::monotonic_us() >= due; }
    const bool manual;
    uint64_t due = os::kForever;  // microseconds on the monotonic clock
    uint64_t period = 0;
};

HANDLE make(Object* object) {
    SetLastError(ERROR_SUCCESS);
    return open_handle(object);
}

}  // namespace

void abandon_mutexes(ThreadObject& thread) {
    for_each_object(
        [](Object& object, void* context) {
            if (object.kind != Kind::Mutex) return;
            ThreadObject& ended = *static_cast<ThreadObject*>(context);
            Mutex& mutex = static_cast<Mutex&>(object);
            SyncGuard guard;
            if (mutex.owner != ended.id) return;
            mutex.owner = 0;
            mutex.depth = 0;
            mutex.left_abandoned = true;
            wake_waiters(mutex);
        },
        &thread);
}

}  // namespace jet2

using jet2::Kind;
using jet2::SyncGuard;

extern "C" {

HANDLE CreateEventA(SECURITY_ATTRIBUTES*, BOOL manual, BOOL initial, const char*) {
    return jet2::make(new jet2::Event(manual != FALSE, initial != FALSE));
}
HANDLE CreateEventW(SECURITY_ATTRIBUTES*, BOOL manual, BOOL initial, const wchar_t*) {
    return jet2::make(new jet2::Event(manual != FALSE, initial != FALSE));
}

BOOL SetEvent(HANDLE handle) {
    jet2::Ref<jet2::Event> event = jet2::handle_as<jet2::Event>(handle, Kind::Event);
    if (!event) return FALSE;
    SyncGuard guard;
    event->set = true;
    jet2::wake_waiters(*event);
    return TRUE;
}

BOOL ResetEvent(HANDLE handle) {
    jet2::Ref<jet2::Event> event = jet2::handle_as<jet2::Event>(handle, Kind::Event);
    if (!event) return FALSE;
    SyncGuard guard;
    event->set = false;
    return TRUE;
}

HANDLE CreateSemaphoreA(SECURITY_ATTRIBUTES*, LONG initial, LONG maximum, const char*) {
    if (maximum <= 0 || initial < 0 || initial > maximum) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return nullptr;
    }
    return jet2::make(new jet2::Semaphore(initial, maximum));
}

BOOL ReleaseSemaphore(HANDLE handle, LONG count, LONG* previous) {
    jet2::Ref<jet2::Semaphore> semaphore = jet2::handle_as<jet2::Semaphore>(handle, Kind::Semaphore);
    if (!semaphore) return FALSE;
    SyncGuard guard;
    if (count <= 0 || count > semaphore->max - semaphore->count) {
        SetLastError(ERROR_TOO_MANY_POSTS);
        return FALSE;
    }
    if (previous) *previous = semaphore->count;
    semaphore->count += count;
    jet2::wake_waiters(*semaphore);
    return TRUE;
}

HANDLE CreateMutexA(SECURITY_ATTRIBUTES*, BOOL initial_owner, const char*) {
    jet2::Mutex* mutex = new jet2::Mutex;
    if (initial_owner) mutex->consume(jet2::current_thread());
    return jet2::make(mutex);
}

BOOL ReleaseMutex(HANDLE handle) {
    jet2::Ref<jet2::Mutex> mutex = jet2::handle_as<jet2::Mutex>(handle, Kind::Mutex);
    if (!mutex) return FALSE;
    const DWORD self = jet2::current_thread().id;
    SyncGuard guard;
    if (mutex->owner != self) {
        SetLastError(ERROR_NOT_OWNER);
        return FALSE;
    }
    if (--mutex->depth == 0) {
        mutex->owner = 0;
        jet2::wake_waiters(*mutex);
    }
    return TRUE;
}

HANDLE CreateWaitableTimerExW(SECURITY_ATTRIBUTES*, const wchar_t*, DWORD flags, DWORD) {
    return jet2::make(new jet2::Timer((flags & CREATE_WAITABLE_TIMER_MANUAL_RESET) != 0));
}

BOOL SetWaitableTimer(HANDLE handle, const LARGE_INTEGER* due, LONG period, PTIMERAPCROUTINE routine, void*, BOOL) {
    jet2::Ref<jet2::Timer> timer = jet2::handle_as<jet2::Timer>(handle, Kind::Timer);
    if (!timer || !due) return FALSE;
    if (routine) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    // Negative: relative to now, in 100 ns units. Positive: an absolute FILETIME.
    long long relative = -due->QuadPart;
    if (due->QuadPart > 0) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        const long long current = (long long)((ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime);
        relative = due->QuadPart - current;
        if (relative < 0) relative = 0;
    }
    SyncGuard guard;
    timer->due = jet2::os::monotonic_us() + (uint64_t)relative / 10;
    timer->period = period > 0 ? (uint64_t)period * 1000 : 0;
    // Waiters recompute how long to sleep.
    for (jet2::WaitNode* node : timer->waiters) jet2::wake_node(*node);
    return TRUE;
}

BOOL CancelWaitableTimer(HANDLE handle) {
    jet2::Ref<jet2::Timer> timer = jet2::handle_as<jet2::Timer>(handle, Kind::Timer);
    if (!timer) return FALSE;
    SyncGuard guard;
    timer->due = jet2::os::kForever;
    return TRUE;
}

}  // extern "C"
