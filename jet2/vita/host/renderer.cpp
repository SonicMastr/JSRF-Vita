// The window, the renderer, the game's start and the render loop on the main thread (host_native/boot.cpp, from "The
// window and the renderer" on, without what belongs to the translation). Like boot.cpp it never returns: the guest
// threads go on using the renderer's queue and the input, so nothing here is destroyed before the process ends.
#include <psp2/kernel/processmgr.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <rhi/gxm_renderer.h>
#include <rhi/rhi.h>
#include <xapi/time.h>
#include <xd3d8/xd3d8.h>
#include <xdsound/xdsound.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include "d3d_globals.h"
#include "frame_arena_plan.h"
#include "frame_recorder.h"
#include "frame_stats.h"
#include "gxm_options.h"
#include "host.h"
#include "log.h"
#include "render_loop.h"
#include "run_measurements.h"
#include "run_setup.h"
#include "thread_layout.h"
#include "vita/budget.h"
#include "vita/frame_arenas.h"

namespace jet2::host {

// When the last frame was presented (the start of the program before the first), for main's stall watch.
std::atomic<uint64_t> g_last_present_ns{0};

uint64_t last_present_ns() { return g_last_present_ns.load(std::memory_order_relaxed); }

namespace {

using ::host::Options;
namespace log = ::host::log;

// The frame recordings' storage, as on the recompiled build (host_native/vita/budget.h: three recordings of 8 MiB
// memblocks, which the gxm renderer draws from in place).
constexpr uint32_t kRecordingBudget = 3;

uint64_t game_ticks() {
    return xapi::performance_ticks_from_ns(xplat_monotonic_ns());
}

struct Recordings {
    uint32_t budget = 0;
    rhi::FrameReservation reservation;
    std::vector<rhi::ArenaBlock> arenas;
    bool uncached = false;
};

bool plan_recordings(const Options& o, bool null_renderer, Recordings& out, std::string& err) {
    const uint32_t arena_mib = o.recording_arena_mib.value_or(::host::native_host::vita::kRecordingArenaMib);
    out.budget = o.recording_budget.value_or(kRecordingBudget);
    if (arena_mib != 0)
        out.reservation = {size_t(arena_mib) << 20, ::host::native_host::vita::kRecordingDraws};
    ::host::FrameArenaRequest request;
    request.vita = true;
    request.renderer = null_renderer ? ::host::FrameArenaRenderer::Other : ::host::FrameArenaRenderer::Gxm;
    request.recording_budget = out.budget;
    request.arena_mib = arena_mib;
    const ::host::FrameArenaPlan plan = ::host::plan_frame_arenas(request);
    out.uncached = plan.uncached;
    if (plan.blocks != 0 && !::host::native_host::vita::allocate_frame_arenas(plan, out.arenas, err)) return false;
    out.reservation.blocks = out.arenas;
    return true;
}

std::unique_ptr<rhi::Backend> create_renderer(const Options& o, const Recordings& recordings, rhi::FrameQueue& queue,
                                              const xkrnl::GuestArenaRange& arena, xplat_window* window,
                                              std::string& err) {
    if (o.renderer == ::host::Renderer::Null) return rhi::create_null_backend();
    rhi::GpuOptions gpu;
    gpu.vita_free_ram_bytes = ::host::native_host::vita::kRendererFreeRamBytes;
    gpu.probe_frames = o.probe_frames;
    gpu.probe_dir = o.probe_dir;
    ::host::apply_gxm_options(o, gpu);
    if (recordings.uncached) gpu.frame_arenas = recordings.arenas;
    // Spec M18-D4.11: the gxm renderer maps the guest arena and draws resident vertex runs where they lie. Without
    // it every run is copied into the frame's slots, which the title stage overflows (4.2 MB in a frame).
    if (o.d3d_resident) gpu.resident_memory = rhi::ArenaBlock{static_cast<uint8_t*>(arena.base), arena.size, 0};
    gpu.frame_queued_for_ns = [&queue] { return queue.queued_for_ns(); };
    gpu.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
    return rhi::create_gxm_renderer(window, gpu, err);
}

[[noreturn]] void end_run(const ::host::LoopResult& result) {
    switch (result.end) {
        case ::host::LoopEnd::GuestStopped:
            end_process(0, std::string("guest stopped: ") + xkrnl::describe(result.reason));
        case ::host::LoopEnd::WindowClosed: end_process(0, "user quit");
        case ::host::LoopEnd::RunForElapsed: end_process(0, "run-for elapsed");
        case ::host::LoopEnd::BackendFailed: break;
    }
    end_process(1, "rhi: " + result.error);
}

}  // namespace

void run_game(const Options& o, xkrnl::Kernel& kernel, const xkrnl::GuestArenaRange& arena) {
    std::string err;
    const bool null_renderer = o.renderer == ::host::Renderer::Null;

    Recordings recordings;
    if (!plan_recordings(o, null_renderer, recordings, err)) end_process(1, err);
    static rhi::FrameQueue frames(2, recordings.budget, recordings.reservation);
    ::host::keep_frames_for_run(frames, o, recordings.budget != 0);
    // xd3d8 takes the Direct3D globals by pointer (platform/d3d_globals.h), so it is given them here.
    xd3d8::set_services(xd3d8::Services{&frames, jet2_d3d_globals,
                                        reinterpret_cast<const uint8_t*>(&jet2_d3d_tables), nullptr});
    // The recorder's mode and ring and the instruments' options, as the recompiled build sets them (spec M18-D4.5).
    if (!::host::set_up_measurements(o, err)) end_process(1, err);

    // Spec M18-D5: the kernel's threads by role, before start_services creates the timer/DPC and tick threads and the
    // entry thread starts the game. The game's main loop runs on the entry thread (game_entry.cpp), which is the
    // layout's game thread: the kernel knows it by its start routine, and it places itself when it starts.
    ::host::install_thread_layout(o.thread_layout, o.game_cpu, game_entry_point(), false, o.cpu3_in_use);
    if (o.thread_layout != ::host::ThreadLayout::Default)
        place_game_thread(::host::placement_of(::host::ThreadRole::Game, o.thread_layout, o.game_cpu, 0, false,
                                               o.cpu3_in_use));
    if (o.thread_layout == ::host::ThreadLayout::M18)
        log::write(log::Level::Info, "thread layout: m18, CPU3 %s", o.cpu3_in_use ? "in use" : "not used");

    // The window is only an event-pump record on the Vita (libs/xplat/src/vita/window.cpp); input needs it.
    xplat_window* const window = xplat_window_create_ex("JSRF", 640, 480, 0);
    if (!window) end_process(1, std::string("window: ") + xplat_last_error());
    ::host::native_host::vita::log_free_memory("before renderer");
    const std::unique_ptr<rhi::Backend> backend = create_renderer(o, recordings, frames, arena, window, err);
    if (!backend) end_process(1, "rhi: " + err);
    // After the renderer: the GPU clock reads 0 until the GPU is powered (spec M16-D10).
    if (!o.stock_clocks) ::host::native_host::vita::raise_clocks();
    ::host::native_host::vita::log_free_memory("after renderer");
    xd3d8::set_gpu_vertex_recording(backend->supports_nv2a_vertices());
    ::host::set_up_resident_vertices(o, arena);   // spec M18-D4.11
    log::write(log::Level::Info, "rhi: %s renderer", backend->name());

    ::host::RunInput input;
    const ::host::lockstep::LockstepHeader header;
    if (!::host::set_up_input(o, header, input, err)) end_process(1, err);
    std::vector<std::unique_ptr<xdsound::AudioOutput>> audio_outputs;
    if (!::host::set_up_audio(o, audio_outputs, err)) end_process(1, err);

    set_catch_up(o.catch_up_ticks);
    if (o.catch_up_ticks > 1)
        log::write(log::Level::Info, "catch-up: at most %u game ticks per shown frame (--catch-up)",
                   unsigned(o.catch_up_ticks));
    kernel.start_services();
    const uint64_t boot_start_ns = xplat_monotonic_ns();
    if (!kernel.start_entry_thread(game_entry_point(), kGameStackBytes, err)) end_process(1, "entry thread: " + err);

    ::host::FrameStats stats([] { return game_ticks(); }, 30);
    stats.set_tick_counter([] { return game_tick_count(); });
    ::host::RenderLoopHooks hooks;
    hooks.pump_events = [] { return xplat_pump_events() == 1; };
    hooks.poll_exit = [&kernel] { return kernel.wait_for_exit_for(0); };
    hooks.now_ns = [] { return xplat_monotonic_ns(); };
    // Spec M18-D5: the render thread was created at 160 and raises itself to its row's 96 once SDL's audio thread,
    // which takes its priority from its creator's, has made its first callback (host_native/boot.cpp).
    bool render_raise_pending = o.thread_layout == ::host::ThreadLayout::M18;
    hooks.frame_presented = [window, &stats, &o, &audio_outputs, &render_raise_pending](uint64_t presented,
                                                                                       uint64_t now_ns) {
        g_last_present_ns.store(now_ns, std::memory_order_relaxed);
        if (render_raise_pending && ::host::audio_threads_started(audio_outputs)) {
            render_raise_pending = false;
            const xplat_placement raised =
                ::host::placement_of(::host::ThreadRole::Render, o.thread_layout, o.game_cpu, 0);
            if (xplat_thread_set_own_placement(raised))
                log::write(log::Level::Info, "render thread: priority %d from frame %llu (spec M18-D5)",
                           raised.vita_priority, static_cast<unsigned long long>(presented));
            else
                log::write(log::Level::Warn, "render thread: could not raise its priority to %d", raised.vita_priority);
        }
        if (presented % 60 == 0) {
            const std::string title = "JSRF - frame " + std::to_string(presented);
            xplat_window_set_title(window, title.c_str());
        }
        if (const std::optional<std::string> line = stats.on_frame(presented, now_ns))
            log::write(log::Level::Info, "%s", line->c_str());
    };
    hooks.warn = [](const std::string& line) { log::write(log::Level::Warn, "%s", line.c_str()); };
    const uint64_t deadline =
        o.run_for_seconds ? boot_start_ns + uint64_t(o.run_for_seconds) * 1'000'000'000 : 0;
    const ::host::LoopResult result = ::host::run_render_loop(*backend, frames, hooks, deadline);
    xd3d8::stop_recorder();
    ::host::native_host::vita::log_exit_memory();
    end_run(result);   // the process ends here, with the renderer and the queue still alive for the guest threads
}

}  // namespace jet2::host
