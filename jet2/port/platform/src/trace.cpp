// The main thread's last calls, slow waits and failed opens (trace.h; the port's report is in jet2_platform.h).
#include "trace.h"

#include <jet2_platform.h>
#include <windows.h>

#include <atomic>
#include <set>
#include <string>

#include "os.h"

namespace jet2 {
namespace {

constexpr unsigned kCalls = 8;
constexpr unsigned kSlowWaits = 20;
constexpr size_t kFailedOpens = 100;

struct Call {
    const char* name;
    const void* caller;
    uint64_t us;
};

// Written by the main thread only; the report reads it from the watchdog without a lock: a torn entry at worst.
Call g_calls[kCalls];
std::atomic<unsigned> g_next;
// The main thread is told apart by where its stack is, which costs nothing on the calls that are hot.
uintptr_t g_stack_low, g_stack_high;
std::atomic<unsigned> g_slow_waits;

}  // namespace

void trace_main_stack(const void* near_top, size_t bytes) {
    g_stack_high = (uintptr_t)near_top + 4096;
    g_stack_low = (uintptr_t)near_top - bytes;
}

void trace_call(const char* name, const void* caller) {
    char here;
    const uintptr_t at = (uintptr_t)&here;
    if (at < g_stack_low || at > g_stack_high) return;
    const unsigned slot = g_next.load(std::memory_order_relaxed);
    g_calls[slot % kCalls] = {name, caller, os::monotonic_us()};
    g_next.store(slot + 1, std::memory_order_release);
}

void trace_report(void (*put)(const char* line)) {
    const unsigned next = g_next.load(std::memory_order_acquire);
    const uint64_t now = os::monotonic_us();
    char line[160];
    for (unsigned back = 1; back <= kCalls && back <= next; ++back) {
        const Call call = g_calls[(next - back) % kCalls];
        snprintf(line, sizeof line, "  main thread: %s from %p, %llu ms ago", call.name, call.caller,
                 (unsigned long long)((now - call.us) / 1000));
        put(line);
    }
}

void trace_wait(const char* name, const void* caller, uint64_t began_us, unsigned milliseconds, unsigned result) {
    const uint64_t took = (os::monotonic_us() - began_us) / 1000;
    if (took < 2000 && !(result == WAIT_TIMEOUT && milliseconds >= 100 && milliseconds != INFINITE)) return;
    if (g_slow_waits.fetch_add(1) >= kSlowWaits) return;
    log_line("slow wait: %s from %p took %llu ms (asked %u), result 0x%x (thread %u)", name, caller,
             (unsigned long long)took, milliseconds, result, (unsigned)GetCurrentThreadId());
}

void trace_failed_open(const char* path, const char* why) {
    static os::Mutex* mutex = os::mutex_create();
    static std::set<std::string>* seen = new std::set<std::string>;
    os::mutex_lock(mutex);
    const bool first = seen->size() < kFailedOpens && seen->insert(path).second;
    os::mutex_unlock(mutex);
    if (first) log_line("cannot open %s: %s", path, why);
}

}  // namespace jet2
