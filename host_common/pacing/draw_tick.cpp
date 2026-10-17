#include "pacing/draw_tick.h"

#include <xapi/time.h>
#include <xd3d8/xd3d8.h>
#include <xkrnl/adapter.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include "log.h"

namespace host::pacing {
namespace {

DrawTickServices g_services;
DrawTickConfig g_config;

uint32_t& dword(uint32_t address) {
    return *g_services.dword_at(address);
}

}  // namespace

void set_draw_tick(const DrawTickServices& services, const DrawTickConfig& config) {
    g_services = services;
    g_config = config;
}

uint64_t XCDECL draw_tick_point() {
    const uint64_t stamp = g_services.timestamp();
    const uint32_t game = dword(kGameObjectPointer);
    // 0x00013A80 runs with the object (0x00013F80 passes *(0x0022FCE0)), so this is only a guard.
    if (game == 0) return stamp;
    const uint32_t tick = dword(game + kGameTickOffset);
    if (g_config.on_tick) g_config.on_tick(tick);
    uint32_t& skip_present = dword(game + kSkipPresentOffset);
    // A tick the game leaves unpresented itself (an event transition) has no Present to stand in for.
    if (g_config.skip_every != 0 && skip_present == 0 && tick % g_config.skip_every == g_config.skip_every - 1) {
        skip_present = 1;
        // The Present this tick no longer makes would have waited for the next field (PresentationInterval ONE).
        g_services.wait_for_next_field();
    }
    return stamp;
}

DrawTickServices jsrf_draw_tick_services() {
    DrawTickServices s;
    s.dword_at = [](uint32_t address) { return xmem::host<uint32_t>(address); };
    // As the translation's RDTSC (spec M13-D12): the virtual clock in deterministic mode, read without moving it, on
    // QueryPerformanceCounter's 733 MHz scale; host time otherwise. The caller discards it either way.
    s.timestamp = [] {
        return xapi::performance_ticks_from_ns(xkrnl::virtual_clock_now_ns().value_or(xplat_monotonic_ns()));
    };
    s.wait_for_next_field = &xd3d8::D3DDevice_BlockUntilVerticalBlank;
    return s;
}

DrawTickConfig draw_tick_config(const Options& o, std::function<void(uint32_t tick)> on_tick) {
    DrawTickConfig config;
    config.skip_every = o.skip_draw_every;
    config.on_tick = std::move(on_tick);
    return config;
}

void install_draw_tick(const DrawTickConfig& config, std::vector<lockstep::GameReplacement>& replacements) {
    if (!config.active()) return;
    set_draw_tick(jsrf_draw_tick_services(), config);
    replacements.push_back(lockstep::GameReplacement{
        "draw_tick", reinterpret_cast<const void*>(&draw_tick_point),
        xkrnl::adapter<&draw_tick_point, xkrnl::CallConv::Cdecl>(),
        xkrnl::call_shape<&draw_tick_point, xkrnl::CallConv::Cdecl>()});
    if (config.skip_every != 0)
        log::write(log::Level::Info, "draw tick: the draw and Present of every tick with tick %% %u == %u skipped",
                   unsigned(config.skip_every), unsigned(config.skip_every - 1));
}

}  // namespace host::pacing
