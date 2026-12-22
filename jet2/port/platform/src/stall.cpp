// The stall watch: a thread that notices when frames stop coming, and writes what each thread is doing. By default it
// then traps, so that the system writes a core dump with the stacks.
#include <jet2_platform.h>
#include <windows.h>

#include <stdio.h>

#include <string>

#include "os.h"
#include "threads.h"

namespace jet2 {
namespace {

// Explicitly aligned, so that the atomics stay instructions under -fmax-type-align=1 (windows.h).
typedef uint32_t __attribute__((aligned(4))) Word;

Word g_last_beat_ms;
Word g_limit_ms;
Word g_stop;
HANDLE g_watch;

void trap(const char*) { __builtin_trap(); }
void (*g_action)(const char* report) = trap;

uint32_t now_ms() { return (uint32_t)(os::monotonic_us() / 1000); }

void describe(const ThreadObject& thread, void* context) {
    if (thread.done) return;
    const char* state = thread.suspend_count > 0            ? "suspended"
                        : thread.waiting || thread.parked ? "waiting"
                                                          : "running";
    char line[128];
    snprintf(line, sizeof line, "  thread %u %s (%s) %s\n", (unsigned)thread.id, thread.name,
             placement_for(thread.role, true).name, state);
    *static_cast<std::string*>(context) += line;
}

void report(uint32_t silent_ms) {
    std::string text = "stall: no frame for " + std::to_string(silent_ms) + " ms; threads:\n";
    for_each_thread(describe, &text);
    for (size_t at = 0; at < text.size();) {
        const size_t end = text.find('\n', at);
        log_line("%s", text.substr(at, end - at).c_str());
        at = end + 1;
    }
    log_flush();
    g_action(text.c_str());
}

DWORD watch(void*) {
    bool reported = false;
    uint32_t seen = 0;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        const uint32_t limit = __atomic_load_n(&g_limit_ms, __ATOMIC_RELAXED);
        const uint32_t step = limit / 4;
        Sleep(step < 1 ? 1 : step > 250 ? 250 : step);
        const uint32_t beat = __atomic_load_n(&g_last_beat_ms, __ATOMIC_RELAXED);
        if (beat != seen) reported = false;
        seen = beat;
        const uint32_t silent = now_ms() - beat;
        if (!reported && silent > limit && !__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
            reported = true;
            report(silent);
        }
    }
    return 0;
}

}  // namespace

void heartbeat() { __atomic_store_n(&g_last_beat_ms, now_ms(), __ATOMIC_RELAXED); }

void set_stall_action(void (*action)(const char* report)) { g_action = action; }

void start_stall_watch(unsigned limit_ms) {
    stop_stall_watch();
    __atomic_store_n(&g_limit_ms, limit_ms, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stop, 0, __ATOMIC_RELEASE);
    heartbeat();
    g_watch = start_thread(Role::Watchdog, watch, nullptr);
}

void stop_stall_watch() {
    if (!g_watch) return;
    __atomic_store_n(&g_stop, 1, __ATOMIC_RELEASE);
    WaitForSingleObject(g_watch, INFINITE);
    CloseHandle(g_watch);
    g_watch = nullptr;
}

}  // namespace jet2
