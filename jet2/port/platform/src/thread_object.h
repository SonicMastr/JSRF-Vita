// A thread as a kernel object: what a thread handle names, and what each running thread carries (its park semaphore,
// suspend count and APC queue). Every thread that calls into the layer has one, adopted on first use when the layer
// did not start it (the process's main thread, the C++ library's threads).
#pragma once

#include <deque>
#include <functional>

#include "kernel.h"
#include "os.h"
#include <jet2_platform.h>

namespace jet2 {

struct ThreadObject : Object {
    ThreadObject();
    ~ThreadObject() override;

    bool signaled_for(const ThreadObject&) const override { return done; }

    os::Signal* park;  // the only thing a thread blocks on

    // under sync_lock
    int suspend_count = 0;
    bool done = false;
    DWORD exit_code = STILL_ACTIVE;
    std::deque<std::function<void()>> apcs;
    int pending_io = 0;  // ReadFileEx requests whose completion APC is still to be queued
    WaitNode* waiting = nullptr;
    bool parked = false;  // blocked on a lock or an overlapped result (parking.cpp)

    // set before the thread is visible to others, or only by itself
    DWORD id = 0;
    uint32_t os_id = 0;
    Role role = Role::Unknown;
    int win_priority = THREAD_PRIORITY_NORMAL;  // under sync_lock
    int os_priority = 0;                        // under sync_lock
    const char* name = "adopted";
};

// The calling thread's object.
ThreadObject& current_thread();
// The calling thread is one the layer started: use this object. (Called by the thread's trampoline.)
void adopt_current_thread(ThreadObject* thread);

}  // namespace jet2
