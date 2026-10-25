#include "pacing/draw_tick.h"

#include <xapi/time.h>
#include <xd3d8/xd3d8.h>
#include <xkrnl/adapter.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <atomic>

#include "log.h"
#include "pacing/phase_timers.h"

namespace host::pacing {
namespace {

DrawTickServices g_services;
DrawTickConfig g_config;
// Catch-up's state. Trivially destructible, like everything this hook touches: it runs inside guest code, where MSVC
// must not put an exception record on the game's fs:[0] list (AGENTS "No exception records near guest code").
CatchUpPolicy g_catch_up{1};
std::atomic<uint64_t> g_tick_count{0};

uint32_t& dword(uint32_t address) {
    return *g_services.dword_at(address);
}

}  // namespace

void set_draw_tick(const DrawTickServices& services, const DrawTickConfig& config) {
    g_services = services;
    g_config = config;
    g_catch_up = CatchUpPolicy(config.catch_up_ticks);
    g_tick_count.store(0, std::memory_order_relaxed);
}

uint64_t draw_tick_count() {
    return g_tick_count.load(std::memory_order_relaxed);
}

bool draw_tick_overlap_decision() {
    const uint32_t game = dword(kGameObjectPointer);
    if (game == 0 || !g_config.overlap_decides) return false;
    g_tick_count.fetch_add(1, std::memory_order_relaxed);
    if (g_config.catch_up_ticks <= 1 || g_services.monotonic_ns == nullptr) return false;
    return g_catch_up.should_skip_present(g_services.monotonic_ns(), dword(game + kSkipPresentOffset) != 0);
}

uint64_t XCDECL draw_tick_point() {
    const uint64_t stamp = g_services.timestamp();
    const uint32_t game = dword(kGameObjectPointer);
    // 0x00013A80 runs with the object (0x00013F80 passes *(0x0022FCE0)), so this is only a guard.
    if (game == 0) return stamp;
    const uint32_t tick = dword(game + kGameTickOffset);
    // Spec M18-D1: the update phase ends here (--game-phase-timers), before anything else the hook does.
    if (g_config.phase_tick) g_config.phase_tick(tick);
    if (!g_config.overlap_decides) g_tick_count.fetch_add(1, std::memory_order_relaxed);
    if (g_config.on_tick) g_config.on_tick(tick);
    uint32_t& skip_present = dword(game + kSkipPresentOffset);
    // A tick the game leaves unpresented itself (an event transition) has no Present to stand in for.
    if (g_config.skip_every != 0 && skip_present == 0 && tick % g_config.skip_every == g_config.skip_every - 1) {
        skip_present = 1;
        // The Present this tick no longer makes would have waited for the next field (PresentationInterval ONE).
        g_services.wait_for_next_field();
    }
    // Logic catch-up (spec M16-D12): the policy sees every tick, the game's own unpresented ones included, and may set
    // the same flag. No wait for a field: the next update should run at once.
    if (!g_config.overlap_decides && g_config.catch_up_ticks > 1 && g_services.monotonic_ns != nullptr &&
        g_catch_up.should_skip_present(g_services.monotonic_ns(), skip_present != 0))
        skip_present = 1;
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
    s.monotonic_ns = &xplat_monotonic_ns;
    return s;
}

DrawTickConfig draw_tick_config(const Options& o, std::function<void(uint32_t tick)> on_tick) {
    DrawTickConfig config;
    config.skip_every = o.skip_draw_every;
    config.on_tick = std::move(on_tick);
    // Deterministic mode must stay a function of the input: the command line refuses --catch-up above 1 there, and the
    // Vita's default resolves to 1, so this is only a guard.
    config.catch_up_ticks = o.deterministic ? 1 : o.catch_up_ticks;
    // Spec M18-D1: the phase timers, normal mode only (the command line refuses them with --deterministic; a guard).
    if (o.game_phase_timers && !o.deterministic) config.phase_tick = &phase_draw_tick;
    // Spec M19-D5: the overlap's tail runs the catch-up policy (it must decide before it joins), normal mode only.
    config.overlap_decides = o.overlap_skip_draw && o.draw_thread == DrawThread::Overlap && !o.deterministic &&
                             o.catch_up_ticks > 1;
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
    if (config.catch_up_ticks > 1)
        log::write(log::Level::Info, "catch-up: up to %u game ticks per shown frame (spec M16-D12)",
                   unsigned(config.catch_up_ticks));
    if (config.phase_tick) {
        // The timers exist before the guest runs, so the game thread never constructs them (phase_timers.h).
        phase_timers();
        xd3d8::set_swap_observers(&phase_swap_began, &phase_swap_ended);
        log::write(log::Level::Info, "phase timers: update, draw and swap every 30 frames, draw-phase idle %s (spec M18-D1)",
                   read_cpu_idle().cpus ? "per CPU" : "not on this platform");
    }
}

}  // namespace host::pacing
