#include "scratch_lock.h"

#include <game/recomp/runtime.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <utility>

#include "overrides.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;

// Recursive: a wrapped function may call another (both on the same thread).
std::recursive_mutex g_scratch_lock;
// Counted by thread through the lock's owner only: the thread that holds the lock is the only one that changes it.
thread_local uint32_t t_depth = 0;

// One wrapper per wrapped address, each calling the function its slot held before. A fixed set, as the overrides'
// bridges are (overrides.cpp), because a slot holds a plain function pointer.
constexpr size_t kMaxWrapped = 32;
Function g_wrapped[kMaxWrapped] = {};
size_t g_used = 0;

template <size_t I>
void wrapper(Cpu& c) {
    std::lock_guard<std::recursive_mutex> guard(g_scratch_lock);
    ++t_depth;
    g_wrapped[I](c);
    --t_depth;
}

template <size_t... I>
constexpr std::array<Function, sizeof...(I)> make_wrappers(std::index_sequence<I...>) {
    return {&wrapper<I>...};
}
constexpr auto kWrappers = make_wrappers(std::make_index_sequence<kMaxWrapped>{});

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

}  // namespace

bool install_scratch_lock(const uint32_t* addresses, size_t count, std::string& error) {
    error.clear();
    for (size_t k = 0; k < count; ++k) {
        const DispatchEntry* entry = find_entry(addresses[k]);
        if (!entry || !entry->slot || !*entry->slot) {
            char text[120];
            std::snprintf(text, sizeof text, "native scratch lock: the translation has no slot at 0x%08X",
                          unsigned(addresses[k]));
            error = text;
            return false;
        }
        if (g_used == kMaxWrapped) {
            error = "native scratch lock: more wrapped functions than wrappers";
            return false;
        }
        g_wrapped[g_used] = *entry->slot;   // the translation, or the decompiled row's bridge
        if (!override_with_function(addresses[k], kWrappers[g_used])) {
            error = "native scratch lock: no writable translated slot";
            return false;
        }
        ++g_used;
    }
    return true;
}

void clear_scratch_lock() {
    for (size_t i = 0; i < g_used; ++i) g_wrapped[i] = nullptr;
    g_used = 0;
}

uint32_t scratch_lock_depth() {
    return t_depth;
}

}  // namespace native
