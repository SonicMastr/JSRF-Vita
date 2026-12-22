// Waiting on kernel objects. A blocked thread is a WaitNode on each object it waits for; whoever signals an object
// satisfies the node itself (so an auto-reset event releases exactly one waiter, and a wait-all takes everything at
// once) and posts the thread's park semaphore.
#pragma once

#include <windows.h>

#include <functional>

#include "kernel.h"
#include "thread_object.h"

namespace jet2 {

// WaitForMultipleObjectsEx on objects already referenced; count 0 is a sleep. Returns WAIT_* values.
DWORD wait_for(Object* const* objects, unsigned count, bool all, DWORD milliseconds, bool alertable);

// Called under sync_lock after an object became signalled.
void wake_waiters(Object& object);

// Under sync_lock: wakes a blocked waiter so that it looks again (a timer was set while it waited).
void wake_node(WaitNode& node);

// Under sync_lock: blocks while the thread (the caller) is suspended.
void park_while_suspended(ThreadObject& self, SyncGuard& guard);

// Queues a function for the thread's next alertable wait.
void queue_apc(ThreadObject& thread, std::function<void()> apc);

// A point where a suspended thread stops. (A running thread cannot be stopped from outside on this system.)
void safe_point();

}  // namespace jet2
