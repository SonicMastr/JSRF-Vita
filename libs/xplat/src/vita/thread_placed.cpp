// Why this is per-OS: SDL3 creates every Vita thread at its creator's priority on every CPU
// (external/SDL/src/thread/vita/SDL_systhread.c, sceKernelCreateThread(name, entry, 0, size, 0, 0, NULL)), and a
// thread's CPUs cannot change once it runs (M18 facts §7, MH3's finding). Spec M18-D5's layout pins the game thread,
// the render thread and the DPC thread to one CPU each and puts the others in the common queue, so xplat creates those
// threads itself. VitaSDK psp2/kernel/threadmgr/thread.h:
//   sceKernelCreateThread(name, entry, initPriority, stackSize, attr, cpuAffinityMask, option): a UID, or an error
//   (< 0);
//   sceKernelStartThread(uid, arglen, argp) copies arglen bytes of argp to the new thread's stack and passes the copy;
//   sceKernelWaitThreadEnd(uid, &status, timeout) and sceKernelDeleteThread(uid) end a joined thread;
//   sceKernelExitDeleteThread(status) ends and deletes the calling thread (a detached thread's end);
//   sceKernelChangeThreadPriority(uid, priority), 0 for the calling thread.
#include <psp2/kernel/threadmgr.h>

#include <atomic>
#include <cstring>
#include <new>

#include "common/thread_handle.h"
#include "common/thread_registry.h"

namespace {

// A placed thread's record, shared by its handle and the thread itself until both are done with it. `state` holds
// kDetached when the handle let go and kFinished when the function returned; whichever comes second frees the record.
constexpr int kDetached = 1;
constexpr int kFinished = 2;
struct PlacedThread {
    SceUID uid = -1;
    xplat_thread_fn fn = nullptr;
    void* arg = nullptr;
    std::atomic<int> state{0};
};

// The new thread's entry: argp is the kernel's copy of the record's address (sceKernelStartThread's 4 bytes).
int placed_entry(SceSize, void* argp) {
    PlacedThread* p = nullptr;
    std::memcpy(&p, argp, sizeof p);
    const int result = p->fn(p->arg);
    if (p->state.fetch_or(kFinished, std::memory_order_acq_rel) & kDetached) {
        // Detached: nothing will join, so the thread deletes itself. The census record goes with it.
        xplat::detail::unregister_thread(uint64_t(uint32_t(p->uid)));
        delete p;
        sceKernelExitDeleteThread(result);
    }
    return result;   // the thread becomes dormant; placed_join (or a later detach) deletes it
}

PlacedThread* record_of(const xplat_thread* thread) {
    return static_cast<PlacedThread*>(thread->placed);
}

}  // namespace

extern "C" xplat_thread* xplat_thread_create_placed(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name,
                                                    xplat_placement placement) {
    auto* p = new (std::nothrow) PlacedThread;
    if (!p) return nullptr;
    p->fn = fn;
    p->arg = arg;
    // SDL's default stack for a thread created without a size (SDL_systhread.c VITA_THREAD_STACK_SIZE_DEFAULT).
    const SceSize stack = stack_size ? SceSize(stack_size) : SceSize(0x10000);
    char thread_name[32] = {};
    std::strncpy(thread_name, name ? name : "xplat", sizeof thread_name - 1);
    p->uid = sceKernelCreateThread(thread_name, &placed_entry, placement.vita_priority, stack, 0,
                                   int(placement.vita_cpu_mask), nullptr);
    if (p->uid < 0) {
        delete p;
        return nullptr;
    }
    auto* thread = new (std::nothrow) xplat_thread;
    if (!thread) {
        sceKernelDeleteThread(p->uid);
        delete p;
        return nullptr;
    }
    thread->placed = p;
    // Registered before it starts, as xplat_thread_create's threads are: the census may look for it at once.
    xplat::detail::register_thread(uint64_t(uint32_t(p->uid)), thread_name);
    if (sceKernelStartThread(p->uid, sizeof p, &p) < 0) {
        xplat::detail::unregister_thread(uint64_t(uint32_t(p->uid)));
        sceKernelDeleteThread(p->uid);
        delete p;
        delete thread;
        return nullptr;
    }
    return thread;
}

extern "C" int xplat_thread_set_own_placement(xplat_placement placement) {
    if (placement.vita_priority == 0) return 1;   // "leave it" (xplat.h)
    return sceKernelChangeThreadPriority(0, placement.vita_priority) < 0 ? 0 : 1;
}

namespace xplat::detail {

int placed_join(xplat_thread* thread) {
    PlacedThread* p = record_of(thread);
    int status = 0;
    sceKernelWaitThreadEnd(p->uid, &status, nullptr);
    sceKernelDeleteThread(p->uid);
    unregister_thread(uint64_t(uint32_t(p->uid)));
    delete p;
    delete thread;
    return status;
}

void placed_detach(xplat_thread* thread) {
    PlacedThread* p = record_of(thread);
    delete thread;
    if (p->state.fetch_or(kDetached, std::memory_order_acq_rel) & kFinished) {
        // It already returned and is dormant, or about to be: wait for that, then delete it as a join would.
        sceKernelWaitThreadEnd(p->uid, nullptr, nullptr);
        sceKernelDeleteThread(p->uid);
        unregister_thread(uint64_t(uint32_t(p->uid)));
        delete p;
    }
}

uint64_t placed_id(const xplat_thread* thread) {
    return uint64_t(uint32_t(record_of(thread)->uid));
}

int set_thread_priority_by_id(uint64_t id, xplat_placement placement) {
    if (placement.vita_priority == 0) return 1;
    return sceKernelChangeThreadPriority(SceUID(uint32_t(id)), placement.vita_priority) < 0 ? 0 : 1;
}

}  // namespace xplat::detail

namespace {

// The probe's body never runs: the thread is created dormant and deleted.
int unused_probe_entry(SceSize, void*) {
    return 0;
}

}  // namespace

extern "C" int xplat_cpu_usable(int cpu) {
    if (cpu < 0 || cpu > 3) return 0;
    // SCE_KERNEL_CPU_MASK_USER_0 << cpu (psp2/kernel/cpu.h); CPU3's bit is SCE_KERNEL_CPU_MASK_SYSTEM, which a stock
    // kernel's affinity check refuses at creation.
    const int mask = int(0x00010000u << cpu);
    const SceUID probe = sceKernelCreateThread("xplat cpu probe", &unused_probe_entry, 191, 0x1000, 0, mask, nullptr);
    if (probe < 0) return 0;
    sceKernelDeleteThread(probe);
    return 1;
}
