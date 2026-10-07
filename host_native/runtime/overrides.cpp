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

// What each bridge runs: an adapter, or, with none, a trap naming the function. Written before the game starts
// (override_with_adapter, override_with_trap), read after.
struct Override {
    xkrnl::NativeEntry entry = nullptr;
    const char* trap_name = nullptr;
    uint32_t address = 0;
};
std::array<Override, kMaxOverrides> g_overrides{};
std::mutex g_lock;
size_t g_used = 0;
std::vector<uint32_t> g_overridden;   // the addresses, to put their translations back

void default_trap(const char* name, uint32_t address) {
    std::fprintf(stderr, "native: the game called %s at 0x%08X, which has no replacement\n", name, unsigned(address));
    std::fflush(stderr);
    std::abort();
}
TrapHandler g_trap = &default_trap;

template <size_t I>
void bridge(Cpu& c) {
    const Override& o = g_overrides[I];
    if (o.entry)
        run_adapter(c, o.entry);
    else
        g_trap(o.trap_name, o.address);
}

template <size_t... I>
constexpr std::array<game::recomp::Function, sizeof...(I)> make_bridges(std::index_sequence<I...>) {
    return {&bridge<I>...};
}

constexpr std::array<game::recomp::Function, kMaxOverrides> kBridges =
    make_bridges(std::make_index_sequence<kMaxOverrides>{});

// Points the next bridge at `o` and the translation's slot at that bridge.
bool install(uint32_t address, const Override& o) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_used == kMaxOverrides) {
        std::fprintf(stderr, "native: more than %zu overrides (override at 0x%08X)\n", kMaxOverrides, unsigned(address));
        std::abort();
    }
    g_overrides[g_used] = o;
    if (!game::recomp::set_override(address, kBridges[g_used])) return false;
    ++g_used;
    g_overridden.push_back(address);
    return true;
}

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
    Override o;
    o.entry = entry;
    o.address = address;
    return install(address, o);
}

bool override_with_trap(uint32_t address, const char* name) {
    Override o;
    o.trap_name = name;
    o.address = address;
    return install(address, o);
}

void set_trap_handler(TrapHandler handler) {
    g_trap = handler ? handler : &default_trap;
}

void clear_overrides() {
    std::lock_guard<std::mutex> guard(g_lock);
    for (uint32_t address : g_overridden) game::recomp::set_override(address, nullptr);
    g_overridden.clear();
    g_overrides.fill(Override{});
    g_used = 0;
}

}  // namespace native
