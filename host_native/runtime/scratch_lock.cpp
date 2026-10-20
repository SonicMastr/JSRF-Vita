#include "scratch_lock.h"

#include <game/recomp/runtime.h>
#include <xmem/thread_tag.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <utility>

#include "overrides.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;

ScratchHook g_hook = nullptr;

// One wrapper per wrapped address, each calling the function its slot held before. A fixed set, as the overrides'
// bridges are (overrides.cpp), because a slot holds a plain function pointer.
constexpr size_t kMaxWrapped = 32;
Function g_wrapped[kMaxWrapped] = {};
size_t g_used = 0;

template <size_t I>
void wrapper(Cpu& c) {
    if (g_hook && xmem::thread_tag() != xmem::kDrawThreadTag) g_hook();
    g_wrapped[I](c);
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

bool install_scratch_hook(const uint32_t* addresses, size_t count, ScratchHook hook, std::string& error) {
    error.clear();
    for (size_t k = 0; k < count; ++k) {
        const DispatchEntry* entry = find_entry(addresses[k]);
        if (!entry || !entry->slot || !*entry->slot) {
            char text[120];
            std::snprintf(text, sizeof text, "native scratch hook: the translation has no slot at 0x%08X",
                          unsigned(addresses[k]));
            error = text;
            return false;
        }
        if (g_used == kMaxWrapped) {
            error = "native scratch hook: more wrapped functions than wrappers";
            return false;
        }
        g_wrapped[g_used] = *entry->slot;   // the translation, or the decompiled row's bridge
        if (!override_with_function(addresses[k], kWrappers[g_used])) {
            error = "native scratch hook: no writable translated slot";
            return false;
        }
        ++g_used;
    }
    g_hook = hook;
    return true;
}

void clear_scratch_hook() {
    g_hook = nullptr;
    for (size_t i = 0; i < g_used; ++i) g_wrapped[i] = nullptr;
    g_used = 0;
}

}  // namespace native
