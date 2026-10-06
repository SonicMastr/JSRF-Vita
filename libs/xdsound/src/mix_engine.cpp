#include "mix_engine.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

#include "clock.h"
#include "mixer.h"
#include "xdsound/xdsound.h"

namespace xdsound::detail {
namespace {

constexpr uint64_t kTickTicks = 100'000;        // the mix clock's period: 10 ms of kernel time (M6-D2)
constexpr uint64_t kMaxTickFrames = kMixRate;   // a tick renders at most 1 s: a longer gap (a stalled host) is skipped
constexpr DWORD kDeferred = 1;                  // DS3D_DEFERRED; DS3D_IMMEDIATE is 0

// The mixer and everything the DPC reads, under the mixer lock (a leaf).
std::mutex g_mixer_lock;
Mixer g_mixer;
std::vector<AudioOutput*> g_outputs;
bool g_outputs_set = false;   // the host called set_outputs: jsrf.exe always does, unit tests mostly do not
uint64_t g_last_tick = 0;
bool g_has_last_tick = false;

// Under the API lock.
std::vector<Buffer*> g_buffers;
Listener3d g_listener;
Listener3d g_pending_listener;
bool g_listener_pending = false;

// The kernel timer and DPC of the mix clock. Host memory: only the kernel's timer code touches them.
xkrnl::KTIMER g_timer;
xkrnl::KDPC g_dpc;
std::atomic<bool> g_clock_running{false};

VoiceState voice_state(const Buffer& b) {
    VoiceState v;
    v.data = b.data;
    v.bytes = b.bytes;
    v.format_tag = b.format.wFormatTag;
    v.channels = b.format.nChannels;
    v.bits = b.format.wBitsPerSample;
    v.block_align = b.format.nBlockAlign;
    v.rate = b.frequency != 0 ? b.frequency : b.format.nSamplesPerSec;
    v.playing = b.playing;
    v.looping = b.looping;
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

int16_t to_s16(float x) {
    const float clamped = std::clamp(x, -1.0f, 1.0f);
    return int16_t(clamped * 32767.0f);
}

void arm_next_tick() {
    // The next 10 ms boundary of kernel time, so the ticks keep their phase whatever the DPC's own delay.
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::LARGE_INTEGER due;
    due.QuadPart = -int64_t((now / kTickTicks + 1) * kTickTicks - now);
    xkrnl::KeSetTimer(&g_timer, due, &g_dpc);
}

// The mix clock's DPC: host code at DISPATCH_LEVEL (on the timer/DPC thread, or on the token holder in deterministic
// mode). It takes only the mixer lock and calls no guest code (M6-D9).
void XBOXAPI on_tick(xkrnl::KDPC*, xkrnl::PVOID, xkrnl::PVOID, xkrnl::PVOID) {
    if (!g_clock_running) return;
    mix_until(now());
    arm_next_tick();
}

}  // namespace

void register_buffer(Buffer& b) {
    g_buffers.push_back(&b);
}

void unregister_buffer(Buffer& b) {
    g_buffers.erase(std::remove(g_buffers.begin(), g_buffers.end(), &b), g_buffers.end());
}

void publish(const Buffer& b) {
    const VoiceState v = voice_state(b);
    const std::lock_guard<std::mutex> lock(g_mixer_lock);
    g_mixer.set(&b, v);
}

void withdraw(const Buffer& b) {
    const std::lock_guard<std::mutex> lock(g_mixer_lock);
    g_mixer.remove(&b);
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
    if (g_listener_pending) g_listener = g_pending_listener;
    g_listener_pending = false;
    for (Buffer* b : g_buffers) {
        if (b->has_pending) b->source = b->pending;
        b->has_pending = false;
        publish(*b);
    }
}

void republish_all() {
    for (Buffer* b : g_buffers) publish(*b);
}

Source3d& source_for(Buffer& b, uint32_t apply) {
    if (apply != kDeferred) return b.source;
    if (!b.has_pending) b.pending = b.source;
    b.has_pending = true;
    return b.pending;
}

void after_3d_change(const Buffer& b, uint32_t apply) {
    if (apply != kDeferred) publish(b);
}

void start_mix_clock() {
    {
        const std::lock_guard<std::mutex> lock(g_mixer_lock);
        if (!g_outputs_set || g_clock_running) return;
        g_has_last_tick = false;
    }
    xkrnl::KeInitializeTimerEx(&g_timer, xkrnl::NotificationTimer);
    xkrnl::KeInitializeDpc(&g_dpc, &on_tick, nullptr);
    g_clock_running = true;
    arm_next_tick();
}

void mix_until(uint64_t t) {
    const std::lock_guard<std::mutex> lock(g_mixer_lock);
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
    std::vector<float> mixed(size_t(count) * 2, 0.0f);
    g_mixer.render(first, count, mixed.data());
    std::vector<int16_t> pcm(mixed.size());
    for (size_t i = 0; i < mixed.size(); ++i) pcm[i] = to_s16(mixed[i]);
    for (AudioOutput* out : g_outputs) out->write(pcm.data(), count);
}

void reset_mixing() {
    const std::lock_guard<std::mutex> lock(g_mixer_lock);
    g_mixer = Mixer();
    g_has_last_tick = false;
    g_outputs_set = false;
    g_listener = Listener3d();
    g_pending_listener = Listener3d();
    g_listener_pending = false;
    g_buffers.clear();
}

}  // namespace xdsound::detail

namespace xdsound {

void set_outputs(std::vector<AudioOutput*> outputs) {
    const std::lock_guard<std::mutex> lock(detail::g_mixer_lock);
    detail::g_outputs = std::move(outputs);
    detail::g_outputs_set = true;
}

void flush_outputs() {
    // Best effort: the process may be ending from a crash on the mix clock's own thread, which then holds the lock.
    std::unique_lock<std::mutex> lock(detail::g_mixer_lock, std::try_to_lock);
    if (!lock.owns_lock()) return;
    for (AudioOutput* out : detail::g_outputs) out->flush();
}

}  // namespace xdsound
