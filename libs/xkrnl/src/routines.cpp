// Routines the kernel calls (spec M14-D5, D6): a guest routine's address, or a host routine's id.
#include <xplat/xplat.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "stack_switch.h"
#include "xkrnl/kernel.h"

namespace xkrnl {
namespace {

// Ids start here: the top 64 KB of the 32-bit address space, which no Xbox code occupies (the kernel's own image and
// the GPU's registers sit below it).
constexpr xmem::GuestAddr kFirstHostRoutine = 0xFFFF0000;
constexpr uint32_t kMaxHostRoutines = 256;

struct HostRoutines {
    xplat_mutex* lock = xplat_mutex_create();
    HostRoutine table[kMaxHostRoutines] = {};
    uint32_t count = 0;
};

HostRoutines& host_routines() {
    static HostRoutines routines;
    return routines;
}

// nullptr: detail::default_guest_caller. Atomic: a host sets it once before guest code runs, but a test may change it
// while the kernel's DPC thread is calling routines.
std::atomic<GuestCaller> g_guest_caller{nullptr};

// Host contexts: slot id - 1 holds the object; a released slot holds nullptr and is used again.
struct HostContexts {
    xplat_mutex* lock = xplat_mutex_create();
    std::vector<void*> objects;
};

HostContexts& host_contexts() {
    static HostContexts contexts;
    return contexts;
}

}  // namespace

xmem::GuestAddr host_routine(HostRoutine routine) {
    HostRoutines& r = host_routines();
    xplat_mutex_lock(r.lock);
    uint32_t index = 0;
    while (index < r.count && r.table[index] != routine) ++index;
    if (index == r.count) {
        if (r.count == kMaxHostRoutines) {
            std::fprintf(stderr, "xkrnl: more than %u host routines\n", kMaxHostRoutines);
            std::abort();
        }
        r.table[r.count++] = routine;
    }
    xplat_mutex_unlock(r.lock);
    return kFirstHostRoutine + index;
}

bool is_host_routine(xmem::GuestAddr address) {
    return address >= kFirstHostRoutine;
}

uint32_t host_context(void* object) {
    HostContexts& c = host_contexts();
    xplat_mutex_lock(c.lock);
    size_t slot = 0;
    while (slot < c.objects.size() && c.objects[slot] != object && c.objects[slot] != nullptr) ++slot;
    if (slot == c.objects.size()) c.objects.push_back(nullptr);
    c.objects[slot] = object;
    xplat_mutex_unlock(c.lock);
    return uint32_t(slot + 1);
}

void* host_context_object(uint32_t id) {
    HostContexts& c = host_contexts();
    xplat_mutex_lock(c.lock);
    void* object = id >= 1 && id <= c.objects.size() ? c.objects[id - 1] : nullptr;
    xplat_mutex_unlock(c.lock);
    return object;
}

void release_host_context(uint32_t id) {
    HostContexts& c = host_contexts();
    xplat_mutex_lock(c.lock);
    if (id >= 1 && id <= c.objects.size()) c.objects[id - 1] = nullptr;
    xplat_mutex_unlock(c.lock);
}

void set_guest_caller(GuestCaller caller) {
    g_guest_caller.store(caller);
}

uint32_t call_routine(xmem::GuestAddr fn, const uint32_t* args, uint32_t count) {
    if (is_host_routine(fn)) {
        HostRoutines& r = host_routines();
        xplat_mutex_lock(r.lock);
        const uint32_t index = fn - kFirstHostRoutine;
        const HostRoutine routine = index < r.count ? r.table[index] : nullptr;
        xplat_mutex_unlock(r.lock);
        if (!routine) {
            std::fprintf(stderr, "xkrnl: no host routine 0x%08X\n", unsigned(fn));
            std::abort();
        }
        return routine(args, count);
    }
    const GuestCaller caller = g_guest_caller.load();
    return caller ? caller(fn, args, count) : detail::default_guest_caller(fn, args, count);
}

}  // namespace xkrnl
