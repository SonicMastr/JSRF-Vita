#include "overrides.h"

#include <game/recomp/runtime.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

namespace native {
namespace {

using game::recomp::Cpu;

// The adapter each bridge runs. Written before the game starts (override_with_adapter), read after.
std::array<xkrnl::NativeEntry, kMaxOverrides> g_entries{};
std::mutex g_lock;
size_t g_used = 0;
std::vector<uint32_t> g_overridden;   // the addresses, to put their translations back

template <size_t I>
void bridge(Cpu& c) {
    run_adapter(c, g_entries[I]);
}

template <size_t... I>
constexpr std::array<game::recomp::Function, sizeof...(I)> make_bridges(std::index_sequence<I...>) {
    return {&bridge<I>...};
}

constexpr std::array<game::recomp::Function, kMaxOverrides> kBridges =
    make_bridges(std::make_index_sequence<kMaxOverrides>{});

}  // namespace

void run_adapter(Cpu& c, xkrnl::NativeEntry entry) {
    xkrnl::GuestFrame frame;
    frame.eax = c.eax;
    frame.ecx = c.ecx;
    frame.edx = c.edx;
    frame.esp = c.esp;
    entry(frame);
    // ECX comes back as it was (the adapter only reads it), and so does EDX unless the result is 64 bits: a host
    // function that called guest code meanwhile (an APC during a wait) cannot leave that code's ECX and EDX behind.
    c.eax = frame.eax;
    c.ecx = frame.ecx;
    c.edx = frame.edx;
    c.esp = frame.esp;
    if (frame.returns_float) c.st0 = frame.st0;
    c.returns_float = frame.returns_float;
}

bool override_with_adapter(uint32_t address, xkrnl::NativeEntry entry) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_used == kMaxOverrides) {
        std::fprintf(stderr, "native: more than %zu overrides (override at 0x%08X)\n", kMaxOverrides, unsigned(address));
        std::abort();
    }
    g_entries[g_used] = entry;
    if (!game::recomp::set_override(address, kBridges[g_used])) return false;
    ++g_used;
    g_overridden.push_back(address);
    return true;
}

void clear_overrides() {
    std::lock_guard<std::mutex> guard(g_lock);
    for (uint32_t address : g_overridden) game::recomp::set_override(address, nullptr);
    g_overridden.clear();
    g_entries.fill(nullptr);
    g_used = 0;
}

}  // namespace native
