// CreateThread and the thread functions. A suspended thread stops at its next safe point (a wait or a sleep): the
// Vita's kernel has no call to stop a running thread from outside.
#include "threads.h"

#include <jet2_platform.h>
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <vector>

#include "sync_objects.h"
#include "wait.h"

namespace jet2 {
namespace {

std::vector<ThreadObject*>& live_threads() {  // under sync_lock
    static std::vector<ThreadObject*>* list = new std::vector<ThreadObject*>;
    return *list;
}

std::map<const void*, Role>& routines() {  // under sync_lock
    static std::map<const void*, Role>* map = new std::map<const void*, Role>;
    return *map;
}

std::map<const void*, const char*>& routine_names() {  // under sync_lock
    static auto* map = new std::map<const void*, const char*>;
    return *map;
}

thread_local const char* t_next_name = nullptr;
thread_local Role t_next_role = Role::Unknown;
thread_local bool t_has_next_role = false;

struct Start {
    ThreadObject* thread;
    LPTHREAD_START_ROUTINE routine;
    void* parameter;
};

// The thread is over: its handle signals, waiters wake and the reference it held on its object goes.
void finish(ThreadObject& self, DWORD code) {
    abandon_mutexes(self);
    {
        SyncGuard guard;
        self.done = true;
        self.exit_code = code;
        std::vector<ThreadObject*>& live = live_threads();
        live.erase(std::remove(live.begin(), live.end(), &self), live.end());
        wake_waiters(self);
    }
    adopt_current_thread(nullptr);
    release(&self);
}

void thread_main(void* argument) {
    const Start start = *static_cast<Start*>(argument);
    delete static_cast<Start*>(argument);
    adopt_current_thread(start.thread);
    {
        // The creator holds the thread back until it has stored the ids (and CREATE_SUSPENDED until a resume).
        SyncGuard guard;
        park_while_suspended(*start.thread, guard);
    }
    finish(*start.thread, start.routine(start.parameter));
}

void log_stack(uint32_t os_id) {
    uintptr_t base = 0;
    size_t bytes = 0;
    if (os::thread_stack(os_id, &base, &bytes))
        log_line("thread %u stack at %p, %u bytes", (unsigned)os_id, (const void*)base, (unsigned)bytes);
}

Role role_for(const void* routine) {
    if (t_has_next_role) {
        t_has_next_role = false;
        return t_next_role;
    }
    SyncGuard guard;
    const auto found = routines().find(routine);
    return found == routines().end() ? Role::Unknown : found->second;
}

HANDLE create(Role role, SIZE_T stack, LPTHREAD_START_ROUTINE routine, void* parameter, DWORD flags, DWORD* id) {
    const Placement placement = placement_for(role, cpu3_usable());
    ThreadObject* thread = new ThreadObject;
    thread->role = role;
    const char* name = t_next_name ? t_next_name : name_of_routine(reinterpret_cast<const void*>(routine));
    t_next_name = nullptr;
    if (!name) name = role == Role::Unknown ? "unnamed" : placement.name;
    thread->name = name;
    thread->os_priority = vita_priority(placement, THREAD_PRIORITY_NORMAL);
    thread->suspend_count = (flags & CREATE_SUSPENDED) ? 2 : 1;  // one of them is the creator's hold
    retain(thread);                                              // the running thread's reference

    const os::ThreadSpec spec{name, thread->os_priority, placement.cpu_mask,
                              std::max<size_t>(stack, placement.stack_bytes)};
    Start* start = new Start{thread, routine, parameter};
    uint32_t os_id = 0;
    if (!os::thread_start(thread_main, start, spec, &os_id)) {
        delete start;
        release(thread);
        release(thread);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
    {
        SyncGuard guard;
        thread->id = thread->os_id = os_id;
        live_threads().push_back(thread);
        if (--thread->suspend_count == 0) os::signal_post(thread->park);
    }
    log_line("thread %u: %s, routine %p, cpu mask 0x%x (the system says 0x%x), priority %d, stack %u%s",
             (unsigned)os_id, name, (const void*)routine, placement.cpu_mask,
             (unsigned)os::thread_cpu_mask(os_id), spec.priority,
             (unsigned)std::max<size_t>(stack, placement.stack_bytes), (flags & CREATE_SUSPENDED) ? ", suspended" : "");
    log_stack(os_id);
    if (id) *id = os_id;
    return open_handle(thread);
}

// Under sync_lock: the priority the thread should now have.
void apply_priority(ThreadObject& thread) {
    const int priority = vita_priority(placement_for(thread.role, cpu3_usable()), thread.win_priority);
    if (priority == thread.os_priority) return;
    thread.os_priority = priority;
    os::thread_set_priority(thread.os_id, priority);
}

// Under sync_lock: an unnamed thread's role is now known.
void place(ThreadObject& thread, Role role) {
    const Placement placement = placement_for(role, cpu3_usable());
    thread.role = role;
    const bool unnamed = !strcmp(thread.name, "unnamed") || !strcmp(thread.name, "adopted");
    if (unnamed) thread.name = placement.name;
    thread.os_priority = vita_priority(placement, thread.win_priority);
    os::thread_set_cpu_mask(thread.os_id, placement.cpu_mask);
    os::thread_set_priority(thread.os_id, thread.os_priority);
    log_line("thread %u (%s) has the place of %s, cpu mask 0x%x (the system says 0x%x), priority %d",
             (unsigned)thread.os_id, thread.name, placement.name, placement.cpu_mask, (unsigned)os::thread_cpu_mask(thread.os_id), thread.os_priority);
    log_stack(thread.os_id);
}

}  // namespace

HANDLE start_thread(Role role, DWORD (*routine)(void*), void* parameter) {
    return create(role, 0, routine, parameter, 0, nullptr);
}

void for_each_thread(void (*visit)(const ThreadObject&, void*), void* context) {
    SyncGuard guard;
    for (const ThreadObject* thread : live_threads()) visit(*thread, context);
}

void register_thread_routine(const void* routine, Role role, const char* name) {
    SyncGuard guard;
    routines()[routine] = role;
    if (name) routine_names()[routine] = name;
}

const char* name_of_routine(const void* routine) {
    SyncGuard guard;
    const auto found = routine_names().find(routine);
    return found == routine_names().end() ? nullptr : found->second;
}

void set_next_thread_name(const char* name) { t_next_name = name; }

const char* name_of(HANDLE handle) {
    Ref<ThreadObject> thread = handle_as<ThreadObject>(handle, Kind::Thread);
    if (!thread) return "";
    SyncGuard guard;
    return thread->name;
}

void set_next_thread_role(Role role) {
    t_next_role = role;
    t_has_next_role = true;
}

void place_current_thread(Role role) {
    ThreadObject& self = current_thread();
    SyncGuard guard;
    self.win_priority = THREAD_PRIORITY_NORMAL;
    place(self, role);
}

Role role_of_routine(const void* routine) {
    SyncGuard guard;
    const auto found = routines().find(routine);
    return found == routines().end() ? Role::Unknown : found->second;
}

Role role_of(HANDLE handle) {
    Ref<ThreadObject> thread = handle_as<ThreadObject>(handle, Kind::Thread);
    if (!thread) return Role::Unknown;
    SyncGuard guard;
    return thread->role;
}

}  // namespace jet2

using jet2::Kind;
using jet2::SyncGuard;
using jet2::ThreadObject;

namespace {
jet2::Ref<ThreadObject> thread_of(HANDLE handle) { return jet2::handle_as<ThreadObject>(handle, Kind::Thread); }
}  // namespace

extern "C" {

HANDLE KernelCreateThread(SECURITY_ATTRIBUTES*, SIZE_T stack, LPTHREAD_START_ROUTINE start, void* parameter,
                          DWORD flags, DWORD* id) {
    if (!start) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return nullptr;
    }
    const jet2::Role role = jet2::role_for(reinterpret_cast<const void*>(start));
    return jet2::create(role, stack, start, parameter, flags, id);
}

void ExitThread(DWORD code) {
    jet2::finish(jet2::current_thread(), code);
    jet2::os::thread_exit_current();
}

BOOL GetExitCodeThread(HANDLE handle, DWORD* code) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread || !code) return FALSE;
    SyncGuard guard;
    *code = thread->done ? thread->exit_code : STILL_ACTIVE;
    return TRUE;
}

DWORD GetThreadId(HANDLE handle) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread) return 0;
    SyncGuard guard;
    return thread->id;
}

DWORD SuspendThread(HANDLE handle) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread) return (DWORD)-1;
    ThreadObject& self = jet2::current_thread();
    SyncGuard guard;
    if (thread->done) return (DWORD)-1;
    const DWORD previous = (DWORD)thread->suspend_count++;
    if (thread.get() == &self) jet2::park_while_suspended(self, guard);
    return previous;
}

DWORD ResumeThread(HANDLE handle) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread) return (DWORD)-1;
    SyncGuard guard;
    const DWORD previous = (DWORD)thread->suspend_count;
    if (previous > 0 && --thread->suspend_count == 0) jet2::os::signal_post(thread->park);
    return previous;
}

BOOL SetThreadPriority(HANDLE handle, int priority) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread) return FALSE;
    ThreadObject& self = jet2::current_thread();
    SyncGuard guard;
    thread->win_priority = priority;
    // Jet2's sound code starts the mixer and raises it to time critical; nothing else does that to a thread it
    // cannot name (CRI's lock raises the calling thread only).
    if (thread->role == jet2::Role::Unknown && priority == THREAD_PRIORITY_TIME_CRITICAL && thread.get() != &self)
        jet2::place(*thread, jet2::Role::Mixer);
    else
        jet2::apply_priority(*thread);
    return TRUE;
}

int GetThreadPriority(HANDLE handle) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread) return THREAD_PRIORITY_ERROR_RETURN;
    SyncGuard guard;
    return thread->win_priority;
}

// Vita threads have no priority boost.
BOOL SetThreadPriorityBoost(HANDLE handle, BOOL) { return thread_of(handle) ? TRUE : FALSE; }

// The Vita has no per-thread cycle counter a program may read; run time and the clock, both at the CPU's 444 MHz,
// stand in for QueryThreadCycleTime and __rdtsc (the host compares the two in its timing report).
BOOL QueryThreadCycleTime(HANDLE handle, ULONG64* cycles) {
    jet2::Ref<ThreadObject> thread = thread_of(handle);
    if (!thread || !cycles) return FALSE;
    *cycles = jet2::os::thread_cpu_us(thread->os_id) * 444;
    return TRUE;
}

unsigned long long jet2_rdtsc(void) { return jet2::os::monotonic_us() * 444; }

}  // extern "C"
