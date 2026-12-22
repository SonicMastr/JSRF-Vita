// The wait engine: WaitForSingleObject and friends, Sleep/SleepEx and APC delivery.
#include "wait.h"

#include <algorithm>
#include <utility>

#include "trace.h"

namespace jet2 {

struct WaitNode {
    ThreadObject* thread;
    Object* const* objects;
    unsigned count;
    bool all;
    int result;  // -1 while not satisfied
};

namespace {

// Under sync_lock: satisfies the node if its objects allow it now. A suspended thread takes nothing (on Windows
// it re-waits after it is resumed, and others may take the object first).
bool try_satisfy(WaitNode& node) {
    ThreadObject& thread = *node.thread;
    if (thread.suspend_count > 0 || node.count == 0) return false;
    if (node.all) {
        for (unsigned i = 0; i < node.count; ++i)
            if (!node.objects[i]->signaled_for(thread)) return false;
        bool abandoned = false;
        for (unsigned i = 0; i < node.count; ++i) {
            node.objects[i]->consume(thread);
            abandoned |= node.objects[i]->abandoned();
        }
        node.result = abandoned ? (int)WAIT_ABANDONED_0 : (int)WAIT_OBJECT_0;
        return true;
    }
    for (unsigned i = 0; i < node.count; ++i) {
        if (!node.objects[i]->signaled_for(thread)) continue;
        node.objects[i]->consume(thread);
        node.result = (node.objects[i]->abandoned() ? (int)WAIT_ABANDONED_0 : (int)WAIT_OBJECT_0) + (int)i;
        return true;
    }
    return false;
}

void register_node(WaitNode& node) {
    for (unsigned i = 0; i < node.count; ++i) node.objects[i]->waiters.push_back(&node);
}

void unregister_node(WaitNode& node) {
    for (unsigned i = 0; i < node.count; ++i) {
        std::vector<WaitNode*>& list = node.objects[i]->waiters;
        list.erase(std::remove(list.begin(), list.end(), &node), list.end());
    }
}

// Under sync_lock: runs the queued APCs, without the lock. True if there was at least one.
bool run_apcs(ThreadObject& self, SyncGuard& guard) {
    bool ran = false;
    while (!self.apcs.empty()) {
        std::function<void()> apc = std::move(self.apcs.front());
        self.apcs.pop_front();
        guard.unlock();
        apc();
        guard.lock();
        ran = true;
    }
    return ran;
}

uint64_t deadline_after(DWORD milliseconds) {
    return milliseconds == INFINITE ? os::kForever : os::monotonic_us() + (uint64_t)milliseconds * 1000;
}

}  // namespace

void wake_waiters(Object& object) {
    if (object.waiters.empty()) return;
    const std::vector<WaitNode*> waiting = object.waiters;  // first come, first served
    for (WaitNode* node : waiting) {
        if (node->result >= 0 || !try_satisfy(*node)) continue;
        unregister_node(*node);
        os::signal_post(node->thread->park);
    }
}

void wake_node(WaitNode& node) { os::signal_post(node.thread->park); }

void park_while_suspended(ThreadObject& self, SyncGuard& guard) {
    while (self.suspend_count > 0) {
        guard.unlock();
        os::signal_wait(self.park, os::kForever);
        guard.lock();
    }
}

void safe_point() {
    ThreadObject& self = current_thread();
    SyncGuard guard;
    park_while_suspended(self, guard);
}

void queue_apc(ThreadObject& thread, std::function<void()> apc) {
    SyncGuard guard;
    thread.apcs.push_back(std::move(apc));
    os::signal_post(thread.park);
}

DWORD wait_for(Object* const* objects, unsigned count, bool all, DWORD milliseconds, bool alertable) {
    ThreadObject& self = current_thread();
    SyncGuard guard;
    park_while_suspended(self, guard);

    WaitNode node{&self, objects, count, all, -1};
    if (try_satisfy(node)) return (DWORD)node.result;
    if (alertable && run_apcs(self, guard)) return WAIT_IO_COMPLETION;

    uint64_t deadline = deadline_after(milliseconds);
    // SleepEx(0, TRUE) in a loop is how the game polls for a read it started: wait a millisecond for the completion
    // rather than spinning on the core (CRI's wxci_wait_trans_comp).
    if (alertable && count == 0 && milliseconds == 0 && self.pending_io > 0) deadline = os::monotonic_us() + 1000;
    if (deadline != os::kForever && deadline <= os::monotonic_us()) return WAIT_TIMEOUT;

    register_node(node);
    self.waiting = &node;
    DWORD result = WAIT_TIMEOUT;
    for (;;) {
        const uint64_t now = os::monotonic_us();
        uint64_t wake = deadline;
        for (unsigned i = 0; i < count; ++i) wake = std::min(wake, objects[i]->next_change_us());
        if (wake > now) {
            guard.unlock();
            os::signal_wait(self.park, wake == os::kForever ? os::kForever : wake - now);
            guard.lock();
        }
        park_while_suspended(self, guard);
        if (node.result >= 0 || try_satisfy(node)) {
            result = (DWORD)node.result;
            break;
        }
        if (alertable && !self.apcs.empty()) {
            unregister_node(node);
            self.waiting = nullptr;
            run_apcs(self, guard);
            return WAIT_IO_COMPLETION;
        }
        if (deadline != os::kForever && os::monotonic_us() >= deadline) break;
    }
    unregister_node(node);
    self.waiting = nullptr;
    return result;
}

namespace {

DWORD wait_now(DWORD count, const HANDLE* handles, BOOL all, DWORD milliseconds, BOOL alertable);

// wait_now, with the call remembered and a slow one logged (trace.h).
DWORD wait_handles(DWORD count, const HANDLE* handles, BOOL all, DWORD milliseconds, BOOL alertable, const void* caller) {
    const char* name = count == 1 ? "WaitForSingleObject" : "WaitForMultipleObjects";
    trace_call(name, caller);
    const uint64_t began = os::monotonic_us();
    const DWORD result = wait_now(count, handles, all, milliseconds, alertable);
    trace_wait(name, caller, began, milliseconds, result);
    return result;
}

DWORD wait_now(DWORD count, const HANDLE* handles, BOOL all, DWORD milliseconds, BOOL alertable) {
    if (count == 0 || count > MAXIMUM_WAIT_OBJECTS || !handles) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    Object* objects[MAXIMUM_WAIT_OBJECTS];
    unsigned referenced = 0;
    for (; referenced < count; ++referenced) {
        Object* object = ref_handle(handles[referenced]);
        if (object && !object->waitable()) {
            release(object);
            object = nullptr;
        }
        if (!object) break;
        objects[referenced] = object;
    }
    DWORD result = WAIT_FAILED;
    if (referenced == count)
        result = wait_for(objects, count, all != FALSE, milliseconds, alertable != FALSE);
    else
        SetLastError(ERROR_INVALID_HANDLE);
    for (unsigned i = 0; i < referenced; ++i) release(objects[i]);
    return result;
}

}  // namespace
}  // namespace jet2

extern "C" {

DWORD WaitForSingleObject(HANDLE handle, DWORD milliseconds) {
    return jet2::wait_handles(1, &handle, FALSE, milliseconds, FALSE, __builtin_return_address(0));
}

DWORD WaitForSingleObjectEx(HANDLE handle, DWORD milliseconds, BOOL alertable) {
    return jet2::wait_handles(1, &handle, FALSE, milliseconds, alertable, __builtin_return_address(0));
}

DWORD WaitForMultipleObjects(DWORD count, const HANDLE* handles, BOOL all, DWORD milliseconds) {
    return jet2::wait_handles(count, handles, all, milliseconds, FALSE, __builtin_return_address(0));
}

DWORD WaitForMultipleObjectsEx(DWORD count, const HANDLE* handles, BOOL all, DWORD milliseconds, BOOL alertable) {
    return jet2::wait_handles(count, handles, all, milliseconds, alertable, __builtin_return_address(0));
}

DWORD SleepEx(DWORD milliseconds, BOOL alertable) {
    jet2::trace_call("Sleep", __builtin_return_address(0));
    if (milliseconds == 0 && !alertable) {
        jet2::safe_point();
        jet2::os::sleep_us(0);
        return 0;
    }
    const DWORD result = jet2::wait_for(nullptr, 0, false, milliseconds, alertable != FALSE);
    if (result == WAIT_IO_COMPLETION) return result;
    if (milliseconds == 0) jet2::os::sleep_us(0);
    return 0;
}

void Sleep(DWORD milliseconds) { SleepEx(milliseconds, FALSE); }

BOOL SwitchToThread(void) {
    jet2::trace_call("SwitchToThread", __builtin_return_address(0));
    jet2::safe_point();
    jet2::os::sleep_us(0);
    return TRUE;
}

void jet2_yield_processor(void) { jet2::os::sleep_us(0); }

DWORD QueueUserAPC(PAPCFUNC function, HANDLE thread, ULONG_PTR parameter) {
    jet2::Ref<jet2::ThreadObject> target = jet2::handle_as<jet2::ThreadObject>(thread, jet2::Kind::Thread);
    if (!target || !function) return 0;
    jet2::queue_apc(*target, [function, parameter] { function(parameter); });
    return 1;
}

}  // extern "C"
