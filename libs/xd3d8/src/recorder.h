#pragma once
// The front's side of the Direct3D recorder (spec M18-D4.1, D4.2, D4.3, D4.5): every entry runs its front part and
// hands its back part over as a packet through here.
//   - `inline` (today's behaviour, the default): a packet is built on the stack and the back runs it at once, inside the
//     call, reading direct views of the live bytes; nothing is copied and nothing waits.
//   - `deferred` (deterministic runs, for tests and the identity runs): packets are copied into the ring with their
//     views staged, and the back runs them on the front's thread only when a wait needs it (D4.3): at a full ring, for a
//     packet over half the ring, at Swap N+1 for frame N's packets (the one-frame lag), and at teardown. That is the
//     latest moment D4.3 allows, so a packet that is not self-contained changes the frame lists.
// `thread` mode (the recorder thread) is plan Task T4's.
#include <xd3d8_back/back_recorder.h>
#include <xd3d8_back/packets.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "texture_cache.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

struct Device;

class Recorder : public TextureSink {
public:
    explicit Recorder(BackRecorder& back) : back_(back) {}
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // Before the first packet (CreateDevice): the mode and, for `deferred`, the ring's size in bytes.
    void set_mode(RecorderMode mode, size_t ring_bytes);
    RecorderMode mode() const { return mode_; }

    // Hands one packet to the back.
    template <typename P>
    void send(P packet) {
        count(staged_bytes(packet));
        if (mode_ == RecorderMode::Inline) {
            back_.run(packet);
            return;
        }
        if constexpr (std::is_same_v<P, SnapshotPacket>) {
            if (planted_unstaged_snapshots_) {
                stage_planted(std::move(packet));
                return;
            }
        }
        stage(std::move(packet));
    }

    // PLANTED, tests only: deferred mode keeps snapshot packets' views on the live shadows (stage_packet_unstaged).
    void plant_unstaged_snapshots(bool on) { planted_unstaged_snapshots_ = on; }

    // At every Swap, after the frame count moved: the pool's fallbacks at frame 600, from which the faults line counts.
    void frame_presented(uint64_t frames);
    // The vertex pool's heap fallbacks after frame 600 (0 before it). Any thread.
    uint64_t pool_fallbacks_after_frame_600() const;

    // Swap N's one-frame lag (spec M18-D4.3): before Present N is sent, waits until the back has run Present N-1, the
    // last packet of the previous frame. Then notes where Present N will be in the ring. Nothing in `inline` mode.
    void before_present();
    void after_present();
    // Runs every packet sent so far (teardown, destroy_device, the tests). Nothing pending in `inline` mode.
    void drain();

    // TextureSink: the texture bookkeeping's commands, as texture packets (spec M18-D4.2).
    void create(rhi::TextureId id, const rhi::TextureDesc& desc) override;
    void upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) override;
    void destroy(rhi::TextureId id) override;

    // The `d3d recorder:` line's counts (spec M18-D10), readable on any thread.
    struct Counts {
        std::atomic<uint64_t> packets{0}, bytes{0};
        std::atomic<uint64_t> room_waits{0}, room_ns{0};
        std::atomic<uint64_t> oversize{0}, oversize_ns{0};
        std::atomic<uint64_t> lag_waits{0}, lag_ns{0};
    };
    const Counts& counts() const { return counts_; }
    size_t ring_bytes() const { return ring_ ? ring_->capacity() : 0; }
    // Packets sent so far (the front's thread).
    uint64_t packets_sent() const { return counts_.packets.load(std::memory_order_relaxed); }
    // Packets the back has run from the ring, and packets staged that it has not run yet (0 in `inline` mode).
    uint64_t ring_consumed() const { return ring_ ? ring_->consumed() : 0; }
    uint64_t ring_pending() const { return ring_ ? ring_->produced() - ring_->consumed() : 0; }

private:
    void count(size_t bytes) {
        counts_.packets.fetch_add(1, std::memory_order_relaxed);
        counts_.bytes.fetch_add(bytes, std::memory_order_relaxed);
    }
    // Copies a packet into the ring, running the back first when it needs room; a packet over half the ring runs as
    // `inline` mode runs it, after the ring is empty.
    template <typename P>
    void stage(P packet) {
        const size_t bytes = staged_bytes(packet);
        if (!ring_->fits_ever(bytes)) {
            const uint64_t start = now_ns();
            drain();
            counts_.oversize.fetch_add(1, std::memory_order_relaxed);
            counts_.oversize_ns.fetch_add(now_ns() - start, std::memory_order_relaxed);
            back_.run(packet);   // nothing is pending, so its direct views read what they would have staged
            return;
        }
        if (stage_packet(*ring_, std::move(packet))) {
            ring_->publish();
            return;
        }
        // Room (spec M18-D4.2): the back frees a quarter of the ring, or the packet's bytes if more, so a back that
        // is behind is not run for every packet.
        const uint64_t start = now_ns();
        const size_t wanted = std::max(ring_->capacity() / 4, bytes);
        while (ring_->free_bytes() < wanted && run_one()) {}
        counts_.room_waits.fetch_add(1, std::memory_order_relaxed);
        counts_.room_ns.fetch_add(now_ns() - start, std::memory_order_relaxed);
        for (;;) {
            if (stage_packet(*ring_, std::move(packet))) break;   // not moved from when it does not fit
            if (!run_one()) {
                // The ring is empty, and a packet within half of it fits an empty ring, padding included.
                if (!stage_packet(*ring_, std::move(packet))) staging_failed();
                break;
            }
        }
        ring_->publish();
    }
    template <typename P>
    void stage_planted(P packet) {
        while (!stage_packet_unstaged(*ring_, packet)) {
            if (!run_one()) staging_failed();
        }
        ring_->publish();
    }
    [[noreturn]] static void staging_failed();
    // Runs the oldest packet in the ring on this thread; false when there is none.
    bool run_one();
    static uint64_t now_ns();

    BackRecorder& back_;
    RecorderMode mode_ = RecorderMode::Inline;
    std::unique_ptr<PacketRing> ring_;
    // The ring's packet count right after the previous frame's Present was staged (the lag's target), and after this
    // frame's (the next one's).
    uint64_t previous_present_end_ = 0;
    Counts counts_;
    bool planted_unstaged_snapshots_ = false;
    std::atomic<bool> reached_frame_600_{false};
    std::atomic<uint64_t> pool_fallbacks_at_600_{0};
};

// The `d3d recorder:` and `d3d recorder faults:` lines (spec M18-D10), in their T2 form: the thread's counts read 0.
std::string format_recorder_line(const Device& d);
std::string format_recorder_faults_line(const Device& d);
// Logs both (every 600 frames at Swap, and at exit through stop_recorder).
void log_recorder_lines(const Device& d);

}  // namespace xd3d8::detail
