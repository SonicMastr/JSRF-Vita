#include "errors.h"

#include <atomic>
#include <cstddef>
#include <cstdio>

namespace jet2::gxm {
namespace {

std::atomic<ErrorLog> g_log{nullptr};
std::atomic<void*> g_context{nullptr};
std::atomic<uint32_t> g_failed{0};
std::atomic<const char*> g_logged[64];   // the calls already logged; more than the renderer names

bool first_of(const char* what) {
    for (std::atomic<const char*>& slot : g_logged) {
        const char* held = nullptr;
        if (slot.compare_exchange_strong(held, what)) return true;
        if (held == what) return false;
    }
    return false;
}

}  // namespace

void set_error_log(ErrorLog log, void* context) {
    g_context.store(context);
    g_log.store(log);
}

bool note_result(const char* what, int result) {
    if (result >= 0) return true;
    g_failed.fetch_add(1, std::memory_order_relaxed);
    const ErrorLog log = g_log.load();
    if (log != nullptr && first_of(what)) {
        char line[160];
        std::snprintf(line, sizeof line, "gxm: %s failed with 0x%08x (logged once)", what,
                      static_cast<unsigned>(result));
        log(g_context.load(), line);
    }
    return false;
}

uint32_t failed_calls() { return g_failed.load(std::memory_order_relaxed); }

}  // namespace jet2::gxm
