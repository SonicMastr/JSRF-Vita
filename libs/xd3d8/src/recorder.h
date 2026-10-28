#pragma once
// The front's side of the Direct3D recorder (spec M18-D4.1, D4.2, D4.3, D4.5): every entry runs its front part and
// hands its back part over as a packet through here.
//   - `inline` (today's behaviour, the default): a packet is built on the stack and the back runs it at once, inside the
//     call, reading direct views of the live bytes; nothing is copied and nothing waits.
//   - `deferred` (deterministic runs, for tests and the identity runs): packets are copied into the ring with their
//     views staged, and the back runs them on the front's thread only when a wait needs it (D4.3): at a full ring, for a
//     packet over half the ring, at Swap N+1 for frame N's packets (the one-frame lag), and at teardown. That is the
//     latest moment D4.3 allows, so a packet that is not self-contained changes the frame lists.
//   - `thread`: packets are copied into the ring as in `deferred`, and the recorder thread runs them as they become
//     visible (recorder_thread.h). The front publishes at check points: every draw and Immediate packet, every Present,
//     every wait and the 32nd packet since the last (spec M18-D4.6). It waits for the back only when the ring is full,
//     for a packet over half the ring, and at Swap N+1 until the back has run Present N.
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

#include "change_census.h"
#include "recorder_thread.h"
#include "texture_cache.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

struct Device;

class Recorder : public TextureSink {
public:
    explicit Recorder(BackRecorder& back) : back_(back) {}
    // Stops the recorder thread, if there is one, after it has run everything the front published.
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // Before the first packet (CreateDevice): the mode and, for `deferred` and `thread`, the ring's size in bytes.
    // `thread` starts the recorder thread with `thread_config`'s placement.
    void set_mode(RecorderMode mode, size_t ring_bytes, const RecorderThreadConfig& thread_config = {});
    RecorderMode mode() const { return mode_; }
    // How staging copies the views (--d3d-copy; xd3d8_back/capture_copy.h). Any time on the front's thread.
    void set_capture_copy(CaptureCopy copy) { copy_ = copy; }
    CaptureCopy capture_copy_kind() const { return copy_; }

    // Hands one packet to the back. It is taken by reference: inline mode runs it where it is, and staging copies it
    // into the ring once (moving what it owns). A pending state batch goes first (spec M24-D3).
    template <typename P>
    void send(P&& packet) {
        if (!batch_.empty()) flush_batch();
        send_now(std::forward<P>(packet));
    }

    // Spec M24-D3: SetTransform's and SetVertexShaderConstant's packets. In `deferred` and `thread` mode they are
    // appended to a batch, which the next other packet, drain() or a full batch sends first as one StateBatchPacket, so
    // the back runs every call in the original order with one packet's staging for the run. `inline` mode, the
    // reference the identity runs compare with, sends each as its own packet, as before.
    void send_transform(uint32_t state, const D3DMATRIX& matrix);
    void send_vertex_constants(uint32_t first, const uint8_t* rows, uint32_t count);

private:
    template <typename P>
    void send_now(P&& packet) {
        using Body = std::decay_t<P>;
        const size_t bytes = staged_bytes(packet);
        // The front is the counts' only writer: plain increments, published once a Swap (publish_counts).
        ++counts_.packets;
        counts_.bytes += bytes;
        if (g_change_census_on) note_census(Body::kType, bytes);   // spec M24-D0, a diagnostic
        if (mode_ == RecorderMode::Inline) {
            back_.run(packet);
            return;
        }
        if (mode_ == RecorderMode::Thread) {
            stage_threaded(std::forward<P>(packet), bytes, Body::kType);
            return;
        }
        if constexpr (std::is_same_v<Body, SnapshotPacket>) {
            if (planted_unstaged_snapshots_) {
                stage_planted(packet);
                return;
            }
        }
        stage(std::forward<P>(packet), bytes);
    }
    // Sends the pending state batch as one StateBatchPacket and empties it (recorder.cpp).
    void flush_batch();

public:
    // PLANTED, tests only: deferred mode keeps snapshot packets' views on the live shadows (stage_packet_unstaged).
    void plant_unstaged_snapshots(bool on) { planted_unstaged_snapshots_ = on; }

    // The vertex pool's heap fallbacks after the back produced frame 600 (0 before it; BackRecorder). Any thread.
    uint64_t pool_fallbacks_after_frame_600() const { return back_.pool_fallbacks_after_frame_600(); }

    // Swap N's one-frame lag (spec M18-D4.3): before Present N is sent, waits until the back has run Present N-1, the
    // last packet of the previous frame. Then notes where Present N will be in the ring. Nothing in `inline` mode.
    void before_present();
    void after_present();
    // Runs (deferred) or waits for (thread) every packet sent so far: teardown, destroy_device, the tests. Nothing is
    // pending in `inline` mode.
    void drain();
    // `thread` mode: hands the back's messages to the kernel's log on this thread and frees the vertex shaders the
    // back retired (spec M18-D4.1, D4.4). At every Swap and every wait; nothing in the other modes.
    void deliver_messages();

    // TextureSink: the texture bookkeeping's commands, as texture packets (spec M18-D4.2).
    void create(rhi::TextureId id, const rhi::TextureDesc& desc) override;
    void upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) override;
    void destroy(rhi::TextureId id) override;

    // The `d3d recorder:` line's counts (spec M18-D10). The front writes them, as plain integers: an atomic
    // read-modify-write per packet is an ldrexd/strexd loop on ARMv7, and heavy sends about 5,200 packets a tick.
    struct Counts {
        uint64_t packets = 0, bytes = 0;
        uint64_t room_waits = 0, room_ns = 0;
        uint64_t oversize = 0, oversize_ns = 0;
        uint64_t lag_waits = 0, lag_ns = 0;
        uint64_t oversize_bytes = 0;   // the oversize packets' staged sizes, which the front produced itself
    };
    static constexpr size_t kCountFields = 9;
    // The live counts: the front's thread only.
    const Counts& counts() const { return counts_; }
    // Copies the live counts where other threads read them (published_counts): at every Swap, and before the front
    // logs the lines. The front's thread only.
    void publish_counts();
    // The counts as of the last publish_counts. Any thread. Each field is its own relaxed atomic, so a reader may see
    // two publications' fields together, which a log line once a Swap absorbs.
    Counts published_counts() const;
    size_t ring_bytes() const { return ring() ? ring()->capacity() : 0; }
    // Packets sent so far (the front's thread).
    uint64_t packets_sent() const { return counts_.packets; }
    // Packets the back has run from the ring, and packets staged that it has not run yet (0 in `inline` mode).
    uint64_t ring_consumed() const { return ring() ? ring()->consumed() : 0; }
    uint64_t ring_pending() const { return ring() ? ring()->produced() - ring()->consumed() : 0; }
    // `thread` mode: the handshake's counts (check points, waits, timeout and lost wakes) and the message ring's drops;
    // zeros in the other modes. Any thread.
    Handshake::Counters handshake_counts() const;
    uint64_t log_drops() const { return thread_ ? thread_->messages().drops() : 0; }
    // `thread` mode: the recorder's priority boosts and their time (spec M18-D4.6); 0 in the other modes. Any thread.
    uint64_t boosts() const;
    uint64_t boosted_ns() const;

private:
    const PacketRing* ring() const { return thread_ ? &thread_->channel().ring() : ring_.get(); }

    // ---- deferred ----
    // Copies a packet of `bytes` (staged_bytes) into the ring, running the back first when it needs room; a packet over
    // half the ring runs as `inline` mode runs it, after the ring is empty.
    template <typename P>
    void stage(P&& packet, size_t bytes) {
        if (!ring_->fits_ever(bytes)) {
            const uint64_t start = now_ns();
            drain();
            ++counts_.oversize;
            counts_.oversize_bytes += bytes;
            counts_.oversize_ns += now_ns() - start;
            back_.run(packet);   // nothing is pending, so its direct views read what they would have staged
            return;
        }
        // stage_packet moves the packet into the ring only when it fits, so a failed attempt leaves it whole.
        if (stage_packet(*ring_, std::forward<P>(packet), copy_)) {
            ring_->publish();
            return;
        }
        // Room (spec M18-D4.2): the back frees a quarter of the ring, or the packet's bytes if more, so a back that
        // is behind is not run for every packet.
        const uint64_t start = now_ns();
        const size_t wanted = std::max(ring_->capacity() / 4, bytes);
        while (ring_->free_bytes() < wanted && run_one()) {}
        ++counts_.room_waits;
        counts_.room_ns += now_ns() - start;
        for (;;) {
            if (stage_packet(*ring_, std::forward<P>(packet), copy_)) break;
            if (!run_one()) {
                // The ring is empty, and a packet within half of it fits an empty ring, padding included.
                if (!stage_packet(*ring_, std::forward<P>(packet), copy_)) staging_failed();
                break;
            }
        }
        ring_->publish();
    }
    template <typename P>
    void stage_planted(P& packet) {
        while (!stage_packet_unstaged(*ring_, packet)) {
            if (!run_one()) staging_failed();
        }
        ring_->publish();
    }
    // Runs the oldest packet in the ring on this thread; false when there is none.
    bool run_one();

    // ---- thread ----
    // The same for `thread` mode: the waits wait for the recorder thread instead of running the back here, except for
    // a packet over half the ring, which runs here once the thread has emptied the ring (as inline mode runs it).
    template <typename P>
    void stage_threaded(P&& packet, size_t bytes, PacketType type) {
        RingChannel& channel = thread_->channel();
        PacketRing& ring = channel.ring();
        if (!ring.fits_ever(bytes)) {
            const uint64_t start = now_ns();
            wait_until_empty();
            ++counts_.oversize;
            counts_.oversize_bytes += bytes;
            counts_.oversize_ns += now_ns() - start;
            // The thread is idle with nothing to run: the next publication orders this run before its next packet.
            back_.run(packet);
            return;
        }
        if (!stage_packet(ring, std::forward<P>(packet), copy_)) {
            // Room (spec M18-D4.2): a quarter of the ring, or the packet's bytes if more.
            const uint64_t start = now_ns();
            wait_for_room(std::max(ring.capacity() / 4, bytes));
            ++counts_.room_waits;
            counts_.room_ns += now_ns() - start;
            if (!stage_packet(ring, std::forward<P>(packet), copy_)) {
                // The free bytes were split by the ring's end: once it is empty, a packet within half of it fits.
                wait_until_empty();
                if (!stage_packet(ring, std::forward<P>(packet), copy_)) staging_failed();
            }
        }
        // Spec M18-D4.6's check points: every draw and Immediate packet and every Present (Swap), and the 32nd packet
        // since the last; a packet between them is written and not yet published. Only Present's is forced: the others
        // wake a sleeping back once the channel's wake_bytes are unread (batched wakes, handshake.h), and every wait of
        // the front posts it anyway.
        const bool check_point = type == PacketType::Draw || type == PacketType::Immediate ||
                                 type == PacketType::Present || ++since_check_point_ >= kCheckPointPackets;
        if (check_point) {
            channel.check_point(type == PacketType::Present);
            since_check_point_ = 0;
        }
    }
    // The front's waits in `thread` mode, each with the back's messages delivered after it.
    void wait_for_room(size_t bytes);
    void wait_until_empty();
    void wait_until_released(uint64_t position);

    [[noreturn]] static void staging_failed();
    static uint64_t now_ns();

    static constexpr uint32_t kCheckPointPackets = 32;

    BackRecorder& back_;
    RecorderMode mode_ = RecorderMode::Inline;
    CaptureCopy copy_ = CaptureCopy::Plain;         // how staging copies the views (--d3d-copy)
    std::unique_ptr<PacketRing> ring_;              // deferred
    std::unique_ptr<RecorderThread> thread_;        // thread: the ring is its channel's
    uint32_t since_check_point_ = 0;
    // Where the ring stood right after the previous frame's Present was staged (the lag's target): a packet count in
    // `deferred` mode, a byte position in `thread` mode.
    uint64_t previous_present_end_ = 0;
    Counts counts_;
    // The last publish_counts's copy, field by field (Counts' order).
    std::atomic<uint64_t> published_[kCountFields] = {};
    bool planted_unstaged_snapshots_ = false;
    // Counts one packet in the change census, at the frame being recorded (recorder.cpp).
    void note_census(PacketType type, size_t bytes);
    // Spec M24-D3: the pending state batch's records (StateBatchPacket's format), sent when it reaches kBatchBytes.
    // 8 KiB stays far below a quarter of the smallest ring (64 KiB), the room a staged packet waits for.
    std::vector<uint8_t> batch_;
    static constexpr size_t kBatchBytes = 8 * 1024;
};

// The `d3d recorder:`, `d3d recorder wakes:` and `d3d recorder faults:` lines (spec M18-D10).
std::string format_recorder_line(const Device& d);
std::string format_recorder_wakes_line(const Device& d);
std::string format_recorder_faults_line(const Device& d);
// Logs the three (every 600 frames at Swap, at each census window's edges, and at exit through stop_recorder).
void log_recorder_lines(const Device& d);

}  // namespace xd3d8::detail
