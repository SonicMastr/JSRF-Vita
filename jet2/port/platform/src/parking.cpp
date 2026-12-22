// The parking lot: a list of parked threads under sync_lock. Few threads ever contend, so a linear list is enough.
#include "parking.h"

#include <algorithm>
#include <vector>

#include "kernel.h"
#include "thread_object.h"

namespace jet2 {
namespace {

struct Parked {
    const void* address;
    ThreadObject* thread;
    bool woken;
};

std::vector<Parked*>& parked() {
    static std::vector<Parked*>* list = new std::vector<Parked*>;
    return *list;
}

void unpark(const void* address, bool all) {
    SyncGuard guard;
    std::vector<Parked*>& list = parked();
    for (size_t i = 0; i < list.size();) {
        Parked* entry = list[i];
        if (entry->address != address) {
            ++i;
            continue;
        }
        entry->woken = true;
        os::signal_post(entry->thread->park);
        list.erase(list.begin() + (long)i);
        if (!all) return;
    }
}

}  // namespace

bool park(const void* address, bool (*validate)(const void*), const void* context, uint64_t timeout_us) {
    ThreadObject& self = current_thread();
    SyncGuard guard;
    if (!validate(context)) return true;
    Parked entry{address, &self, false};
    parked().push_back(&entry);
    self.parked = true;
    const uint64_t deadline = timeout_us == os::kForever ? os::kForever : os::monotonic_us() + timeout_us;
    // A stale post on the park semaphore (from an earlier wake) only makes the loop look again.
    while (!entry.woken) {
        const uint64_t now = os::monotonic_us();
        if (deadline != os::kForever && now >= deadline) break;
        guard.unlock();
        os::signal_wait(self.park, deadline == os::kForever ? os::kForever : deadline - now);
        guard.lock();
    }
    self.parked = false;
    if (!entry.woken) {
        std::vector<Parked*>& list = parked();
        list.erase(std::remove(list.begin(), list.end(), &entry), list.end());
    }
    return entry.woken;
}

void unpark_one(const void* address) { unpark(address, false); }
void unpark_all(const void* address) { unpark(address, true); }

}  // namespace jet2
