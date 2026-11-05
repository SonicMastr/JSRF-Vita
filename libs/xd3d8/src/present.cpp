// Clear, Swap and the vblank entry points (spec M3a §4.3).
#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <atomic>
#include <string>
#include <utility>

#include "change_census.h"
#include "default_state.h"
#include "device.h"
#include "front_log.h"
#include "frame_builder.h"
#include "shadows.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

Services g_services;
SwapBegan g_swap_began = nullptr;   // spec M18-D1's phase timers (set_swap_observers)
SwapEnded g_swap_ended = nullptr;
FrameFinished g_frame_finished = nullptr;   // spec M18-D10's frame digest log (set_frame_finished)
bool g_resident_vertices = false;           // spec M18-D4.11 (set_resident_vertices)
bool g_discard_recording = false;   // spec M18-D1's --d3d-discard (set_discard_recording)
// Spec M18-D0's scene signature (published_draw_totals): written by Swap, read by the render thread. Each is atomic on
// its own; a reader may see one Swap's frames with the next one's draws, which a window of hundreds of frames absorbs.
std::atomic<uint64_t> g_published_frames{0};
std::atomic<uint64_t> g_published_draws{0};
std::atomic<uint64_t> g_published_run_bytes{0};

float channel(D3DCOLOR color, int shift) {
    return float((color >> shift) & 0xFF) / 255.0f;
}

}  // namespace

void set_services(const Services& services) {
    g_services = services;
    detail::shadows().attach(services.d3d_globals);
    detail::attach_default_state_tables(services.d3d_tables);
}
void set_gpu_vertex_recording(bool enabled) { g_services.gpu_vertex_recording = enabled; }
void set_resident_vertices(bool enabled) { g_resident_vertices = enabled; }
void set_swap_observers(SwapBegan began, SwapEnded ended) {
    g_swap_began = began;
    g_swap_ended = ended;
}
void set_frame_finished(FrameFinished finished) { g_frame_finished = finished; }
void set_discard_recording(bool discard) { g_discard_recording = discard; }
void set_change_census(uint64_t first_frame, uint64_t last_frame) {
    detail::change_census().set_window(first_frame, last_frame);
}

DrawTotals published_draw_totals() {
    DrawTotals t;
    t.frames = g_published_frames.load(std::memory_order_relaxed);
    t.draws = g_published_draws.load(std::memory_order_relaxed);
    t.run_bytes = g_published_run_bytes.load(std::memory_order_relaxed);
    t.discarded = g_discard_recording;
    return t;
}

namespace detail {
bool gpu_vertex_recording_enabled() { return g_services.gpu_vertex_recording; }
bool resident_vertices_enabled() { return g_resident_vertices; }
void wait_for_frames_recycled() {
    if (g_services.frames) g_services.frames->wait_until_drained();
}
bool frames_recycled_through(uint64_t frame_number) {
    return !g_services.frames || g_services.frames->recycled_through(frame_number);
}
bool discard_recording() { return g_discard_recording; }

namespace {

// The back's FrameSink (back_recorder.h): cleared storage from the render queue, acquired when recording starts rather
// than at Swap so buffers completed during intervening guest work can be reused; the frame digest log's hook; the push.
rhi::FrameList acquire_recording(void*) {
    return g_services.frames ? g_services.frames->acquire_frame() : rhi::FrameList{};
}
void frame_done(void*, const rhi::FrameList& frame) {
    if (g_frame_finished) g_frame_finished(frame);   // spec M18-D10: before the queue, which may drop it
}
void push_frame(void*, rhi::FrameList&& frame) {
    if (g_services.frames) g_services.frames->push(std::move(frame));
}

}  // namespace

const FrameSink& front_frame_sink() {
    static const FrameSink sink{&acquire_recording, &frame_done, &push_frame, nullptr};
    return sink;
}

}  // namespace detail

void XBOXAPI D3DDevice_Clear(DWORD Count, GuestPtr<const D3DRECT>, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil) {
    detail::check_front_entry();
    // Spec M8-D3: the clear goes to the open pass, which is on the bound render target (frame_builder.cpp).
    if (Count != 0) xkrnl::warn_once("D3DDevice_Clear", Count, "rectangle clears are treated as full clears");
    rhi::ClearOp c;
    if (Flags & kClearTarget) {
        c.color = true;
        c.rgba[0] = channel(Color, 16);
        c.rgba[1] = channel(Color, 8);
        c.rgba[2] = channel(Color, 0);
        c.rgba[3] = channel(Color, 24);
    }
    if (Flags & kClearZBuffer) {
        c.depth = true;
        c.z = Z;
    }
    if (Flags & kClearStencil) {
        c.stencil = true;
        c.s = uint8_t(Stencil);
    }
    // Each Clear is its own command in the frame's pass (spec M3b §4.3 Clears), so the Z + stencil clear the title
    // makes before its logo overlay (survey §2.2) lands between the draws it separates.
    if (c.color || c.depth || c.stencil) {
        detail::ensure_frame();
        detail::ClearPacket clear;
        clear.op = c;
        detail::device().recorder.send(clear);
    }
}

DWORD XBOXAPI D3DDevice_Swap(DWORD) {
    detail::check_front_entry();
    // Spec M18-D1: the draw phase ends here (--game-phase-timers).
    if (g_swap_began) g_swap_began();
    // Every flag the game passes (0, 2 = BYPASSCOPY, 4 = FINISH; notes §2.4) presents the frame.
    detail::Device& d = detail::device();
    detail::end_frame();    // a Swap with nothing recorded still presents a frame
    ++d.frames_presented;   // the number ensure_frame() gave this frame's BeginFrame
    // Spec M24-D0: after its window's last frame the change census logs its lines, once.
    for (const std::string& line : detail::change_census().on_present(d.frames_presented))
        xkrnl::log(xkrnl::LogLevel::Info, "%s", line.c_str());
    // Spec M18-D0: the scene signature's totals, once a frame.
    uint64_t draws = 0;
    for (const uint64_t n : d.draws.by_kind) draws += n;
    g_published_draws.store(draws, std::memory_order_relaxed);
    g_published_run_bytes.store(d.draws.run_bytes, std::memory_order_relaxed);
    g_published_frames.store(d.frames_presented, std::memory_order_relaxed);
    // The back ends the pass, presents, gives the frame to the digest log and hands it to the queue. Spec M18-D4.3: in
    // deferred mode the back runs frame N-1's packets now (the one-frame lag), and this frame's at the next Swap.
    d.recorder.before_present();
    detail::PresentPacket present;
    present.frame_number = d.frames_presented;
    d.recorder.send(present);
    d.recorder.after_present();
    d.recorder.publish_counts();   // spec M18-D10: what the recorder's lines read on any thread
    if (detail::FrontLog* log = detail::active_front_log()) log->publish();   // spec M26: the `d3d front:` line's
    d.resident_buffers.publish();
    if (g_services.frame_presented) g_services.frame_presented(d.frames_presented);   // spec M4b-D8
    // M3b-D9: every 600th presented frame, the draws since the last line, then the counters restart.
    if (d.frames_presented % detail::kDrawStatsFrames == 0) {
        xkrnl::log(xkrnl::LogLevel::Info, "%s", detail::format_draw_stats(d.stats).c_str());
        detail::log_recorder_lines(d);   // spec M18-D10, every 600 frames
        d.stats = detail::DrawStats{};
    }
    d.vblank.note_swap();
    // PresentationInterval ONE: the game's only frame limiter (notes survey §4 item 5). The original Swap waits for the
    // flip two Swaps back (its fence ring, 0x00198F10; spec M16-D11), which wait_for_swap models in normal mode; in
    // deterministic mode it waits for the next field, as before.
    if (d.params.FullScreen_PresentationInterval == kPresentIntervalOne) d.vblank.wait_for_swap();
    // Spec M18-D1: and the swap phase here, after the pacing wait.
    if (g_swap_ended) g_swap_ended(d.frames_presented);
    return DWORD(d.frames_presented);
}

void stop_recorder() {
    detail::Device* d = detail::current_device();
    if (!d) return;
    // Only the front may run the back here: the ring has one producer and one consumer, and in deferred mode the front
    // is also the consumer. The hosts call this on the render thread at exit while the game thread may still be
    // producing, so the front is found by its thread id, and off it this only logs (spec M18-D4.3's teardown row).
    if (detail::on_front_thread()) {
        d->recorder.drain();
        d->recorder.publish_counts();
        d->resident_buffers.publish();
    }
    detail::log_recorder_lines(*d);
}

void log_recorder_lines() {
    if (const detail::Device* d = detail::current_device()) detail::log_recorder_lines(*d);
}

void XBOXAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback) {
    detail::check_front_entry();
    detail::device().vblank.set_callback(pCallback);
}

void XBOXAPI D3DDevice_BlockUntilVerticalBlank() {
    detail::device().vblank.wait_for_next_field();
}

HRESULT XBOXAPI d3d__FUN_0018D660(GuestPtr<D3DRASTER_STATUS> pRasterStatus) {
    const detail::Device& d = detail::device();
    *pRasterStatus = detail::raster_status_at(d.vblank.clock(), xkrnl::KeQueryInterruptTime());
    return kS_OK;
}

}  // namespace xd3d8
