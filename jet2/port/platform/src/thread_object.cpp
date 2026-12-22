// Each thread's object, created for adopted threads on first use.
#include "thread_object.h"

namespace jet2 {
namespace {
thread_local ThreadObject* t_self = nullptr;
}

ThreadObject::ThreadObject() : Object(Kind::Thread), park(os::signal_create()) {}
ThreadObject::~ThreadObject() { os::signal_destroy(park); }

ThreadObject& current_thread() {
    if (!t_self) {
        // An adopted thread's object lives as long as the process: handles may outlive the thread.
        t_self = new ThreadObject;
        t_self->id = t_self->os_id = os::current_thread_id();
    }
    return *t_self;
}

void adopt_current_thread(ThreadObject* thread) { t_self = thread; }

}  // namespace jet2
