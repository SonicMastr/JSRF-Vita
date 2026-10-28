#include "run_measurements.h"

#include <xd3d8/xd3d8.h>
#include <xkrnl/kernel.h>

#include "audio_stats.h"
#include "frame_digest.h"
#include "log.h"
#include "pacing/game_tick.h"
#include "pacing/phase_timers.h"

namespace host {

namespace {

// --frame-digest-log's file (spec M18-D10). Never freed: frames are finished until the process ends.
FrameDigestLog* g_frame_digests = nullptr;
void digest_finished_frame(const rhi::FrameList& frame) {
    g_frame_digests->add(frame);
}

}  // namespace

void set_up_resident_vertices(const Options& o, const xkrnl::GuestArenaRange& arena) {
    if (!o.d3d_resident || !arena.base) return;
    rhi::set_resident_memory(arena.base, arena.size);
    xd3d8::set_resident_vertices(true);
    log::write(log::Level::Info, "d3d resident: on, the guest arena's %zu MiB: draws name quiet vertex buffers in place "
                                 "(--d3d-resident, spec M18-D4.11)", arena.size >> 20);
}

bool set_up_measurements(const Options& o, std::string& err) {
    // Spec M18-D4.5, D10: the recorder's mode and ring, before the guest starts (CreateDevice applies them).
#if defined(__vita__)
    // Plan Task T4.6 Step 3's sweep (notes/2026-10-19-m18-t4-device.md): 512 KiB matched 256's free-roam median within
    // its spread, ran no packet over half the ring (256 ran about 3,400 a run on the front) and kept the mix clock's
    // ticks within base's; at 1,024 every window lost about 1 fps, the game thread's own time rising 1.4 ms a frame.
    constexpr uint32_t kDefaultRingKib = 512;
#else
    constexpr uint32_t kDefaultRingKib = 16384;
#endif
    const uint32_t ring_kib = o.d3d_ring_kib ? o.d3d_ring_kib : kDefaultRingKib;
    const xd3d8::RecorderMode mode = o.d3d_recorder == D3dRecorder::Deferred ? xd3d8::RecorderMode::Deferred
                                     : o.d3d_recorder == D3dRecorder::Thread ? xd3d8::RecorderMode::Thread
                                                                             : xd3d8::RecorderMode::Inline;
    xd3d8::set_recorder_mode(mode, size_t(ring_kib) * 1024);
    // Spec M18-D4.2: the front's copy of the views in deferred and thread mode.
    xd3d8::set_capture_copy(o.d3d_copy == D3dCopy::Plain ? xd3d8::CaptureCopy::Plain : xd3d8::CaptureCopy::Prefetch);
    const char* const copy_name = o.d3d_copy == D3dCopy::Plain ? "plain" : "prefetch";
    if (mode == xd3d8::RecorderMode::Deferred)
        log::write(log::Level::Info, "d3d recorder: deferred, ring %u KiB, copy %s: frame N's packets run during Swap "
                                     "N+1 (--d3d-recorder deferred, spec M18-D4.5)", ring_kib, copy_name);
    if (mode == xd3d8::RecorderMode::Thread) {
        // Spec M18-D4.5, D4.6, D5: the recorder at the layout's lowest priority (on the Vita not boosted, plan Task T4.6),
        // spinning before it sleeps only under --thread-layout m18, where nothing else runs at its priority.
        xd3d8::RecorderThreadConfig thread;
        thread.placement = placement_of(ThreadRole::Recorder, o.thread_layout, o.game_cpu, 0, false, o.cpu3_in_use);
        thread.boosted = recorder_boosted_placement(o.thread_layout, o.cpu3_in_use);
        if (o.recorder_cpu >= 0) {
            // --recorder-cpu (spec M18-D5): one CPU, never boosted. CPU3 is the system's, and the kernel refuses it to
            // an application unless its affinity check has been lifted, so ask before the thread is made.
            if (!xplat_cpu_usable(o.recorder_cpu)) {
                err = "--recorder-cpu " + std::to_string(o.recorder_cpu) +
                      ": the kernel does not let this application run a thread on that CPU";
                return false;
            }
            thread.placement = thread.boosted = recorder_pinned_placement(o.recorder_cpu);
        }
        // Never on CPU3, where the system's network stack runs (spec M18-D5, the CPU3 amendment; m18-mh3 notes).
        constexpr uint32_t kCpu3Mask = 0x00080000;   // SCE_KERNEL_CPU_MASK_SYSTEM (psp2/kernel/cpu.h)
        thread.may_spin = o.thread_layout == ThreadLayout::M18 && (thread.placement.vita_cpu_mask & kCpu3Mask) == 0;
        xd3d8::set_recorder_thread(thread);
        log::write(log::Level::Info, "d3d recorder: thread, ring %u KiB, copy %s, priority %d (%d boosted), cpus 0x%08X%s "
                                     "(--d3d-recorder thread, spec M18-D4.5)",
                   ring_kib, copy_name, thread.placement.vita_priority, thread.boosted.vita_priority,
                   unsigned(thread.placement.vita_cpu_mask), thread.may_spin ? ", idle spin 50 us" : "");
    }
    xd3d8::set_discard_recording(o.d3d_discard);
    if (o.d3d_change_census) {
        xd3d8::set_change_census(o.d3d_change_census_first, o.d3d_change_census_last);
        log::write(log::Level::Info, "d3d change census: frames %llu-%llu (--d3d-change-census, spec M24-D0)",
                   static_cast<unsigned long long>(o.d3d_change_census_first),
                   static_cast<unsigned long long>(o.d3d_change_census_last));
    }
    if (o.d3d_discard)
        log::write(log::Level::Info, "d3d: recording discarded: no draw or texture reaches the renderer "
                                     "(--d3d-discard, spec M18-D1)");
    if (!o.frame_digest_log.empty()) {
        auto digests = std::make_unique<FrameDigestLog>();
        if (!digests->open(o.frame_digest_log, err)) return false;
        g_frame_digests = digests.release();
        xd3d8::set_frame_finished(&digest_finished_frame);
        log::write(log::Level::Info, "frame digests: one line per finished frame into %s (spec M18-D10)",
                   o.frame_digest_log.string().c_str());
    }
    return true;
}

RunMeasurements::RunMeasurements(const Options& o, const rhi::FrameQueue& queue)
    : queue_(queue), census_(o.thread_census_windows), scenes_(o.scene_windows),
      phase_timers_(o.game_phase_timers && !o.deterministic) {}

void RunMeasurements::frame_presented(uint64_t frames, uint64_t now_ns) {
    // Spec M18-D5: the audio counters, always (base has them), every 600 presented frames.
    if (frames % kAudioLineFrames == 0)
        log::write(log::Level::Info, "%s", format_audio_line(read_audio_counters()).c_str());
    if (phase_timers_) {
        pacing::PhaseWindow window;
        if (pacing::phase_timers().take_window(window))
            log::write(log::Level::Info, "%s", pacing::format_phase_line(window).c_str());
    }
    // Spec M18-D10's thread log: each thread when it first appears (looked for every kThreadLogFrames frames), on the
    // platforms with thread statistics (the Vita).
    if (frames == 1 || frames % kThreadLogFrames == 0) {
        for (const std::string& line : thread_log_lines(sample_registered_threads(), &logged_threads_))
            log::write(log::Level::Info, "%s", line.c_str());
    }
    if (census_.empty() && scenes_.empty()) return;
    // The windows by tick read the game's counter once a frame; the samples are taken only at a window's edges.
    const std::optional<uint32_t> tick = pacing::read_game_tick();
    if (!census_.empty()) {
        const std::vector<std::string> closed = census_.on_frame(frames, tick, [&] {
            // Spec M18-D10: the recorder's lines at each window's edge (a window opens or closes on this frame), so a
            // window's recorder counts are the difference of the lines around it.
            xd3d8::log_recorder_lines();
            return take_census_sample(queue_, counters_, frames, tick, now_ns);
        });
        for (const std::string& line : closed) log::write(log::Level::Info, "%s", line.c_str());
        // A window closed: every thread's placement as it is now, beside the window's lines.
        if (!closed.empty()) {
            for (const std::string& line : thread_log_lines(sample_registered_threads(), nullptr))
                log::write(log::Level::Info, "%s", line.c_str());
        }
    }
    if (!scenes_.empty()) {
        for (const std::string& line : scenes_.on_frame(frames, tick, [] {
                 return SceneSample{xd3d8::published_draw_totals(), xkrnl::last_opened_file()};
             }))
            log::write(log::Level::Info, "%s", line.c_str());
    }
}

void RunMeasurements::run_ended() {
    for (const std::string& line : census_.unfinished_lines()) log::write(log::Level::Info, "%s", line.c_str());
    for (const std::string& line : scenes_.unfinished_lines()) log::write(log::Level::Info, "%s", line.c_str());
    log::write(log::Level::Info, "%s", format_audio_line(read_audio_counters()).c_str());
}

}  // namespace host
