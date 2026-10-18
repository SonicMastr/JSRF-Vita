#include "mix_engine.h"

#include <xkrnl/functions.h>
#include <xkrnl/latency.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

#include "clock.h"
#include "kernel_memory.h"
#include "mixer.h"
#include "xdsound/xdsound.h"

namespace xdsound::detail {
namespace {

constexpr uint64_t kTickTicks = 100'000;        // the mix clock's period: 10 ms of kernel time (M6-D2)
constexpr uint64_t kMaxTickFrames = kMixRate;   // a tick renders at most 1 s: a longer gap (a stalled host) is skipped
constexpr DWORD kDeferredBit = 1;               // DS3D_DEFERRED; the original tests dwApply & 1 (0x0019F48B)

// The mixer and everything the DPC reads, under the mixer lock (a leaf). Timed, so the exit path can wait briefly for
// a tick in progress instead of skipping the dump's last flush.
std::timed_mutex g_mixer_lock;
Mixer g_mixer;
std::vector<AudioOutput*> g_outputs;
bool g_outputs_set = false;   // the host called set_outputs: jsrf.exe always does, unit tests mostly do not
uint64_t g_last_tick = 0;
bool g_has_last_tick = false;
// A tick allocates nothing (M6-D2): the DPC runs at DISPATCH_LEVEL on the timer/DPC thread, where an allocation can
// fail on a full heap or wait for the allocator's lock. A cold-cache GLES2 run on the Vita (2026-10-18) died in this
// path's operator new once a runtime shader compile had taken the whole newlib heap. So the mixer renders a tick into
// g_render_chunk, one block of frames at a time, and each block's samples are converted into g_pcm, sized for the
// longest tick when the host sets outputs (set_outputs, before the game starts); the outputs still get one write a
// tick, as before. 480 frames are one 10 ms tick, so an on-time tick is one block.
constexpr uint32_t kRenderChunkFrames = 480;
float g_render_chunk[size_t(kRenderChunkFrames) * 2];
std::vector<int16_t> g_pcm;

// Under the API lock.
struct RegisteredBuffer {
    Buffer* buffer;
    VoiceState staged;
    bool ready = false;
};
// Staging grows with registration, not with a per-frame commit. The API lock
// keeps these host pointers alive until the prepared group is published.
std::vector<RegisteredBuffer> g_buffers;
Listener3d g_listener;
Listener3d g_pending_listener;
bool g_listener_pending = false;

// The kernel timer and DPC of the mix clock, in the kernel pool (spec M14-D5: kernel objects live in guest memory),
// whose lifetime they share.
xkrnl::KTIMER* g_timer = nullptr;
xkrnl::KDPC* g_dpc = nullptr;
std::atomic<bool> g_clock_running{false};
// Spec M18-D5's late mix ticks: the boundary (kernel interrupt time, 100 ns) the clock's timer was last armed for,
// written and read on the mix clock's own path (start_mix_clock, then the DPC), and how late each DPC ran after it.
// The threshold is D5's: no tick later than 10 ms.
uint64_t g_tick_due = 0;
xkrnl::LatencyHistogram g_tick_lateness(10'000'000);

VoiceState voice_state(const Buffer& b) {
    VoiceState v;
    // The mixer is pure host code over host pointers: the guest address is converted here, when the voice is published.
    v.data = b.data ? xmem::host<const uint8_t>(b.data) : nullptr;
    v.bytes = b.bytes;
    v.format_tag = b.format.wFormatTag;
    v.channels = b.format.nChannels;
    v.bits = b.format.wBitsPerSample;
    v.block_align = b.format.nBlockAlign;
    v.rate = b.frequency != 0 ? b.frequency : b.format.nSamplesPerSec;
    v.playing = b.playing;
    v.looping = b.looping;
    v.streamed = b.owns_data;   // created with its own memory: a stream the game refills (M6-D3)
    v.loop_start = b.loop_start;
    v.loop_length = b.loop_length;
    v.position = b.position;
    v.position_time = b.position_time;
    // Volume and headroom are attenuations in millibels (M6-D6).
    const float gain = millibels_to_gain(b.volume - LONG(b.headroom));
    const StereoGain spatial = b.is3d ? spatialize(b.source, g_listener) : StereoGain{};
    v.gain_left = gain * spatial.left;
    v.gain_right = gain * spatial.right;
    return v;
}

void publish_staged() {
    const bool changed = std::any_of(g_buffers.begin(), g_buffers.end(),
        [](const RegisteredBuffer& entry) { return entry.ready; });
    if (!changed) return;
    // M16 deferred audio publication: do the gain/spatial work before this leaf
    // lock, then expose one coherent commit instead of locking for every voice.
    const std::lock_guard<std::timed_mutex> lock(g_mixer_lock);
    for (auto& entry : g_buffers) {
        if (!entry.ready) continue;
        g_mixer.set(entry.buffer, entry.staged);
        entry.ready = false;
    }
}

int16_t to_s16(float x) {
    const float clamped = std::clamp(x, -1.0f, 1.0f);
    return int16_t(clamped * 32767.0f);
}

void arm_next_tick() {
    // The next 10 ms boundary of kernel time, so the ticks keep their phase whatever the DPC's own delay.
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    g_tick_due = (now / kTickTicks + 1) * kTickTicks;
    xkrnl::LARGE_INTEGER due;
    due.QuadPart = -int64_t(g_tick_due - now);
    xkrnl::KeSetTimer(xmem::GuestPtr<xkrnl::KTIMER>::from(g_timer), due, xmem::GuestPtr<xkrnl::KDPC>::from(g_dpc));
}

// The mix clock's DPC: host code at DISPATCH_LEVEL (on the timer/DPC thread, or on the token holder in deterministic
// mode). It takes only the mixer lock and calls no guest code (M6-D9). A host routine (spec M14-D5).
uint32_t on_tick(const uint32_t*, uint32_t) {
    if (!g_clock_running) return 0;
    const uint64_t t = now();
    note_tick_ran(g_tick_due, t);
    mix_until(t);
    arm_next_tick();
    return 0;
}

}  // namespace

void note_tick_ran(uint64_t due, uint64_t ran) {
    if (due == 0) return;   // not armed yet
    g_tick_lateness.record(ran > due ? (ran - due) * 100 : 0);   // 100 ns ticks to nanoseconds
}

xkrnl::LatencyHistogram& tick_lateness() {
    return g_tick_lateness;
}

void register_buffer(Buffer& b) {
    g_buffers.push_back(RegisteredBuffer{&b, VoiceState{}, false});
}

void unregister_buffer(Buffer& b) {
    g_buffers.erase(std::remove_if(g_buffers.begin(), g_buffers.end(),
        [&b](const RegisteredBuffer& entry) { return entry.buffer == &b; }), g_buffers.end());
}

void publish(const Buffer& b) {
    const VoiceState v = voice_state(b);
    const std::lock_guard<std::timed_mutex> lock(g_mixer_lock);
    g_mixer.set(&b, v);
}

void withdraw(const Buffer& b) {
    const std::lock_guard<std::timed_mutex> lock(g_mixer_lock);
    g_mixer.remove(&b);
}

const VoiceState* published_voice(const Buffer& b) {
    return g_mixer.find(&b);
}

Listener3d& listener() {
    return g_listener;
}

Listener3d& pending_listener() {
    if (!g_listener_pending) g_pending_listener = g_listener;   // a first deferred change starts from the current
    return g_pending_listener;
}

void mark_listener_pending() {
    g_listener_pending = true;
}

void commit_deferred() {
    // The game commits every frame (0x00168596), so only what can have changed is republished: every 3D buffer when
    // the listener moved, otherwise the buffers with pending settings. A 2D buffer does not depend on the listener.
    const bool listener_moved = g_listener_pending;
    if (g_listener_pending) g_listener = g_pending_listener;
    g_listener_pending = false;
    for (auto& entry : g_buffers) {
        Buffer* b = entry.buffer;
        const bool changed = b->has_pending;
        if (b->has_pending) b->source = b->pending;
        b->has_pending = false;
        entry.ready = changed || (listener_moved && b->is3d);
        if (entry.ready) entry.staged = voice_state(*b);
    }
    publish_staged();
}

void republish_3d() {
    for (auto& entry : g_buffers) {
        entry.ready = entry.buffer->is3d;
        if (entry.ready) entry.staged = voice_state(*entry.buffer);
    }
    publish_staged();
}

void commit_listener() {
    if (!g_listener_pending) return;
    g_listener = g_pending_listener;
    g_listener_pending = false;
}

bool is_deferred(uint32_t apply) {
    return (apply & kDeferredBit) != 0;
}

Source3d& source_for(Buffer& b, uint32_t apply) {
    if (!is_deferred(apply)) {
        // An immediate call first commits the buffer's own deferred settings, as the original's voice does.
        if (b.has_pending) b.source = b.pending;
        b.has_pending = false;
        return b.source;
    }
    if (!b.has_pending) b.pending = b.source;
    b.has_pending = true;
    return b.pending;
}

void after_3d_change(const Buffer& b, uint32_t apply) {
    if (!is_deferred(apply)) publish(b);
}

void start_mix_clock() {
    {
        const std::lock_guard<std::timed_mutex> lock(g_mixer_lock);
        if (!g_outputs_set || g_clock_running) return;
        g_has_last_tick = false;
    }
    g_timer = static_cast<xkrnl::KTIMER*>(pool_alloc(sizeof(xkrnl::KTIMER)));
    g_dpc = static_cast<xkrnl::KDPC*>(pool_alloc(sizeof(xkrnl::KDPC)));
    if (!g_timer || !g_dpc) {
        // The mix clock is part of every run (M6-D2), and the pool is guest memory the game sized: a full pool this
        // early is a broken boot, not something to run without.
        std::fprintf(stderr, "xdsound: no pool memory for the mix clock\n");
        std::abort();
    }
    xkrnl::KeInitializeTimerEx(xmem::GuestPtr<xkrnl::KTIMER>::from(g_timer), xkrnl::NotificationTimer);
    xkrnl::KeInitializeDpc(xmem::GuestPtr<xkrnl::KDPC>::from(g_dpc), xkrnl::host_routine(&on_tick), 0);
    g_clock_running = true;
    arm_next_tick();
}

void mix_until(uint64_t t) {
    const std::lock_guard<std::timed_mutex> lock(g_mixer_lock);
    if (!g_has_last_tick || t < g_last_tick) {
        g_last_tick = t;
        g_has_last_tick = true;
        return;
    }
    uint64_t first = output_frame_at(g_last_tick);
    const uint64_t end = output_frame_at(t);
    g_last_tick = t;
    if (end - first > kMaxTickFrames) first = end - kMaxTickFrames;
    const uint32_t count = uint32_t(end - first);
    if (count == 0 || g_outputs.empty()) return;   // muted without a dump: the clock ticks, nothing is rendered
    // Every output frame is a function of its index alone (mixer.h), and each frame's voices are summed in the same
    // order whatever the block, so rendering in blocks gives the samples one call would.
    for (uint32_t done = 0; done < count; done += kRenderChunkFrames) {
        const uint32_t frames = std::min(kRenderChunkFrames, count - done);
        std::fill(g_render_chunk, g_render_chunk + size_t(frames) * 2, 0.0f);
        g_mixer.render(first + done, frames, g_render_chunk);
        for (size_t i = 0; i < size_t(frames) * 2; ++i) g_pcm[size_t(done) * 2 + i] = to_s16(g_render_chunk[i]);
    }
    for (AudioOutput* out : g_outputs) out->write(g_pcm.data(), count);
}

void reset_mixing() {
    const std::lock_guard<std::timed_mutex> lock(g_mixer_lock);
    g_mixer = Mixer();
    g_has_last_tick = false;
    g_outputs_set = false;
    g_listener = Listener3d();
    g_pending_listener = Listener3d();
    g_listener_pending = false;
    g_buffers.clear();
    buffer_table().clear();
    forget_directsound_objects();
}

}  // namespace xdsound::detail

namespace xdsound {

void set_outputs(std::vector<AudioOutput*> outputs) {
    const std::lock_guard<std::timed_mutex> lock(detail::g_mixer_lock);
    detail::g_outputs = std::move(outputs);
    detail::g_outputs_set = true;
    // The samples of the longest tick (one second, 192,000 bytes), set aside once here so no tick allocates.
    if (!detail::g_outputs.empty() && detail::g_pcm.empty()) detail::g_pcm.resize(size_t(detail::kMaxTickFrames) * 2);
}

void flush_outputs() {
    // The process ends on the main thread while the mix clock may be inside a tick (in deterministic mode, on the run
    // token's holder): wait for it, but not forever, in case that thread can no longer run.
    std::unique_lock<std::timed_mutex> lock(detail::g_mixer_lock, std::chrono::milliseconds(250));
    if (!lock.owns_lock()) return;
    for (AudioOutput* out : detail::g_outputs) out->flush();
}

xkrnl::LatencySummary mix_tick_lateness() {
    return detail::tick_lateness().summary();
}

uint64_t audio_underruns() {
    // The outputs are set once, before the game starts, and live until the process ends; each one's count is atomic.
    uint64_t total = 0;
    for (const AudioOutput* out : detail::g_outputs) total += out->underruns();
    return total;
}

}  // namespace xdsound
