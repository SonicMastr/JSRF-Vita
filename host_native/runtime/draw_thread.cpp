#include "draw_thread.h"

#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstdio>

#include "guest_calls.h"
#include "overrides.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;

// A semaphore wait with no deadline: xplat's waits take one, so this one waits in long steps until a post comes.
constexpr uint64_t kWaitStepNs = 1000000000ull;
void wait_for(xplat_semaphore* s) {
    while (!xplat_semaphore_wait_timeout_ns(s, kWaitStepNs)) {
    }
}

// The worker and its one job. The caller writes the job before it posts `posted` and reads the result after it takes
// `done`; the worker reads the job after it takes `posted` and writes the result before it posts `done`. The
// semaphores order those accesses, so the job needs no lock.
struct Worker {
    xplat_thread* thread = nullptr;
    xplat_semaphore* posted = nullptr;
    xplat_semaphore* done = nullptr;
    DrawJobHooks hooks;
    bool stopping = false;
    Cpu* caller = nullptr;
    Function function = nullptr;
    xkrnl::ThreadIdentity identity = nullptr;
    std::atomic<uint64_t> jobs{0};
};
Worker g_worker;

Function g_draw_translation = nullptr;
Function g_present_translation = nullptr;

int worker_main(void*) {
    for (;;) {
        wait_for(g_worker.posted);
        if (g_worker.stopping) return 0;
        // First: the worker makes no kernel call before it, so the kernel never adopts it (an adopted thread takes
        // pool and a stack block, which would move every later allocation; spec M19-D2).
        xkrnl::impersonate(g_worker.identity);
        if (g_worker.hooks.begin) g_worker.hooks.begin();
        // The worker's own Cpu, the one host code it runs reaches through thread_cpu(): first use sets up the thread's
        // floating-point environment (M15-D13) and reads the impersonated thread's guest stack and KPCR, and the caller's
        // registers then replace them all.
        Cpu& mine = thread_cpu();
        mine = *g_worker.caller;
        g_worker.function(mine);
        *g_worker.caller = mine;
        if (g_worker.hooks.end) g_worker.hooks.end();
        xkrnl::end_impersonation();
        g_worker.jobs.fetch_add(1, std::memory_order_relaxed);
        xplat_semaphore_post(g_worker.done);
    }
}

void draw_job(Cpu& c) { run_on_draw_worker(c, g_draw_translation); }
void present_job(Cpu& c) { run_on_draw_worker(c, g_present_translation); }

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

// The entry at `address` when the translation has it with a function, a slot that still holds it (no other override)
// and the original's RET n; otherwise null with `error` naming it.
const DispatchEntry* usable_entry(uint32_t address, uint32_t ret_bytes, std::string& error) {
    const DispatchEntry* entry = find_entry(address);
    if (!entry || !entry->function || !entry->slot || *entry->slot != entry->function ||
        entry->ret_bytes != ret_bytes) {
        char text[160];
        std::snprintf(text, sizeof text,
                      "native draw thread requires the translation of 0x%08X in its own slot with RET %u",
                      unsigned(address), unsigned(ret_bytes));
        error = text;
        return nullptr;
    }
    return entry;
}

}  // namespace

bool start_draw_worker(uint32_t host_stack_bytes, const DrawJobHooks& hooks, std::string& error) {
    if (g_worker.thread) return true;
    g_worker.hooks = hooks;
    g_worker.stopping = false;
    g_worker.posted = xplat_semaphore_create(0);
    g_worker.done = xplat_semaphore_create(0);
    if (g_worker.posted && g_worker.done)
        g_worker.thread = xplat_thread_create(&worker_main, nullptr, host_stack_bytes, "draw worker");
    if (!g_worker.thread) {
        error = "native draw thread: cannot start the worker";
        stop_draw_worker();
        return false;
    }
    return true;
}

void stop_draw_worker() {
    if (g_worker.thread) {
        g_worker.stopping = true;
        xplat_semaphore_post(g_worker.posted);
        xplat_thread_join(g_worker.thread);
        g_worker.thread = nullptr;
    }
    if (g_worker.posted) xplat_semaphore_destroy(g_worker.posted);
    if (g_worker.done) xplat_semaphore_destroy(g_worker.done);
    g_worker.posted = g_worker.done = nullptr;
    g_worker.hooks = DrawJobHooks{};
}

void run_on_draw_worker(Cpu& c, Function function) {
    g_worker.caller = &c;
    g_worker.function = function;
    g_worker.identity = xkrnl::current_thread_identity();
    xplat_semaphore_post(g_worker.posted);
    // The caller waits in host code, outside the kernel: to the kernel its thread is the worker until the job ends.
    wait_for(g_worker.done);
}

uint64_t draw_jobs() {
    return g_worker.jobs.load(std::memory_order_relaxed);
}

bool install_draw_thread(DrawThreadMode mode, bool& installed, std::string& error) {
    installed = false;
    error.clear();
    if (mode == DrawThreadMode::Off) return true;
    if (!g_worker.thread) {
        error = "native draw thread: the worker is not started";
        return false;
    }
    // Both entries are checked before either slot changes.
    const DispatchEntry* draw = usable_entry(kDrawPhase, kDrawPhaseRetBytes, error);
    if (!draw) return false;
    const DispatchEntry* present = usable_entry(kWrapperPresent, kWrapperPresentRetBytes, error);
    if (!present) return false;
    g_draw_translation = draw->function;
    g_present_translation = present->function;
    if (!override_with_function(kDrawPhase, &draw_job) || !override_with_function(kWrapperPresent, &present_job)) {
        error = "native draw thread: no writable translated slot";
        return false;
    }
    installed = true;
    return true;
}

}  // namespace native
