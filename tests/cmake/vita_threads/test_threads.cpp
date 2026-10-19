// The PS Vita's placed threads (spec M18-D5; libs/xplat/src/vita/thread_placed.cpp) against a shim of the kernel's
// thread calls: what reaches sceKernelCreateThread (the priority, the CPU mask, the stack), that the thread runs its
// function with its argument, how join and detach end it, and the priority changes. Each kernel thread is a std::thread.
#include <xplat/xplat.h>

#include <psp2/kernel/threadmgr.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common/thread_handle.h"

namespace {

struct FakeThread {
    std::string name;
    int priority = 0;
    int mask = 0;
    SceSize stack = 0;
    SceKernelThreadEntry entry = nullptr;
    std::vector<unsigned char> args;   // the kernel's copy of argp
    std::thread host;
    int result = 0;
    bool exit_deleted = false;
    bool deleted = false;
};

std::mutex g_lock;
std::map<SceUID, FakeThread> g_threads;
SceUID g_next_uid = 0x40010001;
std::vector<std::pair<SceUID, int>> g_priority_calls;
thread_local SceUID g_current = 0;

int fail(const char* what) {
    std::fprintf(stderr, "vita_threads: %s\n", what);
    return 1;
}

}  // namespace

SceUID sceKernelCreateThread(const char* name, SceKernelThreadEntry entry, int priority, SceSize stack, SceUInt,
                             int mask, const SceKernelThreadOptParam*) {
    const std::lock_guard<std::mutex> lock(g_lock);
    const SceUID uid = g_next_uid++;
    FakeThread& t = g_threads[uid];
    t.name = name;
    t.priority = priority;
    t.mask = mask;
    t.stack = stack;
    t.entry = entry;
    return uid;
}

int sceKernelStartThread(SceUID uid, SceSize arglen, void* argp) {
    const std::lock_guard<std::mutex> lock(g_lock);
    FakeThread& t = g_threads.at(uid);
    t.args.assign(static_cast<unsigned char*>(argp), static_cast<unsigned char*>(argp) + arglen);
    t.host = std::thread([uid, &t] {
        g_current = uid;
        const int result = t.entry(SceSize(t.args.size()), t.args.data());
        const std::lock_guard<std::mutex> inner(g_lock);
        if (!t.exit_deleted) t.result = result;
    });
    return 0;
}

int sceKernelWaitThreadEnd(SceUID uid, int* status, SceUInt*) {
    std::thread* host = nullptr;
    {
        const std::lock_guard<std::mutex> lock(g_lock);
        host = &g_threads.at(uid).host;
    }
    if (host->joinable()) host->join();
    const std::lock_guard<std::mutex> lock(g_lock);
    if (status) *status = g_threads.at(uid).result;
    return 0;
}

int sceKernelDeleteThread(SceUID uid) {
    const std::lock_guard<std::mutex> lock(g_lock);
    g_threads.at(uid).deleted = true;
    return 0;
}

// The real call ends the calling thread; the fake records it and lets placed_entry return.
int sceKernelExitDeleteThread(int status) {
    const std::lock_guard<std::mutex> lock(g_lock);
    FakeThread& t = g_threads.at(g_current);
    t.exit_deleted = true;
    t.result = status;
    return 0;
}

int sceKernelChangeThreadPriority(SceUID uid, int priority) {
    const std::lock_guard<std::mutex> lock(g_lock);
    g_priority_calls.emplace_back(uid, priority);
    return 0;
}

// thread_registry.cpp's xplat_thread_register_current needs it; the placed threads register by their UID.
extern "C" uint64_t xplat_thread_current_id(void) {
    return uint64_t(uint32_t(g_current));
}

namespace {

struct Work {
    std::atomic<bool> release{false};
    std::atomic<bool> ran{false};
};

int work(void* arg) {
    Work& w = *static_cast<Work*>(arg);
    w.ran = true;
    while (!w.release) std::this_thread::yield();
    return 7;
}

bool registered(SceUID uid, const char* name) {
    std::vector<xplat_thread_record> records(xplat_thread_registry(nullptr, 0));
    records.resize(xplat_thread_registry(records.data(), records.size()));
    for (const xplat_thread_record& r : records)
        if (r.id == uint64_t(uint32_t(uid))) return std::strcmp(r.name, name) == 0;
    return false;
}

FakeThread& fake(SceUID uid) {
    const std::lock_guard<std::mutex> lock(g_lock);
    return g_threads.at(uid);
}

}  // namespace

int main() {
    // A placed thread: the render row of spec M18-D5 on CPU1, created at 160 with the main thread's 512 KiB stack.
    Work w;
    xplat_placement render{};
    render.vita_priority = 160;
    render.vita_cpu_mask = 0x20000;   // SCE_KERNEL_CPU_MASK_USER_1
    render.desktop_level = XPLAT_PRIORITY_NORMAL;
    xplat_thread* t = xplat_thread_create_placed(&work, &w, 512u << 10, "render", render);
    if (!t) return fail("create_placed returned NULL");
    const SceUID uid = SceUID(xplat::detail::placed_id(t));
    if (fake(uid).priority != 160 || fake(uid).mask != 0x20000 || fake(uid).stack != (512u << 10))
        return fail("sceKernelCreateThread did not get the placement");
    if (fake(uid).name != "render") return fail("the thread's name");
    if (!registered(uid, "render")) return fail("the census registry");
    while (!w.ran) std::this_thread::yield();
    // Raised to 96 once it runs (the render thread after the audio thread's first callback), then the boost's pair.
    xplat_placement raised = render;
    raised.vita_priority = 96;
    if (xplat::detail::set_thread_priority_by_id(uint64_t(uint32_t(uid)), raised) != 1) return fail("by id");
    xplat_placement keep = render;
    keep.vita_priority = 0;   // "leave it"
    if (xplat::detail::set_thread_priority_by_id(uint64_t(uint32_t(uid)), keep) != 1) return fail("leave it");
    if (g_priority_calls != std::vector<std::pair<SceUID, int>>{{uid, 96}}) return fail("the priority calls");
    w.release = true;
    if (xplat::detail::placed_join(t) != 7) return fail("join's result");
    if (!fake(uid).deleted || fake(uid).exit_deleted) return fail("a joined thread is deleted by the join");
    if (registered(uid, "render")) return fail("a joined thread leaves the registry");

    // The calling thread's own placement: 0 changes nothing.
    g_priority_calls.clear();
    xplat_placement own{};
    own.vita_priority = 159;
    if (xplat_thread_set_own_placement(own) != 1) return fail("own placement");
    own.vita_priority = 0;
    if (xplat_thread_set_own_placement(own) != 1) return fail("own placement 0");
    if (g_priority_calls != std::vector<std::pair<SceUID, int>>{{0, 159}}) return fail("own placement's call");

    // Detached while it runs: the thread ends itself with sceKernelExitDeleteThread.
    Work running;
    xplat_placement common{};
    common.vita_priority = 191;
    xplat_thread* d = xplat_thread_create_placed(&work, &running, 0, "detached", common);
    if (!d) return fail("create detached");
    const SceUID duid = SceUID(xplat::detail::placed_id(d));
    if (fake(duid).stack != 0x10000 || fake(duid).mask != 0) return fail("defaults: SDL's stack, every CPU");
    while (!running.ran) std::this_thread::yield();
    xplat::detail::placed_detach(d);
    running.release = true;
    fake(duid).host.join();
    if (!fake(duid).exit_deleted || fake(duid).result != 7) return fail("a detached thread deletes itself");

    // Detached after it returned: the detach waits for it and deletes it.
    Work finished;
    finished.release = true;
    xplat_thread* e = xplat_thread_create_placed(&work, &finished, 0, "finished", common);
    if (!e) return fail("create finished");
    const SceUID euid = SceUID(xplat::detail::placed_id(e));
    fake(euid).host.join();
    xplat::detail::placed_detach(e);
    if (!fake(euid).deleted || fake(euid).exit_deleted) return fail("a finished thread is deleted by the detach");
    std::puts("vita_threads: ok");
    return 0;
}
