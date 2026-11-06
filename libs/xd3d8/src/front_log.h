#pragma once
// Spec M26: the Direct3D front on its own core. In --d3d-front deferred and thread mode the game thread does at each
// D3D call only what the Xbox's D3D did at the call (copy the bytes it put in the push buffer, and the writes to guest
// memory the game can read), and hands the call over as a record in a log in guest memory; the front runs the calls
// from the log later: in deferred mode on the game thread at each drain (the identity test), in thread mode on a front
// thread of its own as the log fills.
//
// The log is a ring of records, each a multiple of 8 bytes and never across the ring's end:
//   - a call: the row's adapter, ECX and EDX, then the stack as the adapter reads it (a return-address word, then the
//     stack argument dwords, with each captured argument pointing at its copy), then the copies;
//   - a store: a write to the D3D shadow region (the game's own, or a call's made on the game thread), whose bytes the
//     front copies into its view of the region (shadows.h g_front_shadows);
//   - a wrap: the rest of the ring up to its end is unused, the next record is at its start.
// Positions are byte counts since the start, so the ring offset is the position modulo the capacity (a power of two).
#include <xd3d8_back/handshake.h>
#include <xkrnl/adapter.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include "shadows.h"
#include "state.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

// Why a call ran on the game thread after a drain (the `d3d front:` line's sync counts).
enum class SyncReason : uint8_t {
    Row,           // a sync row (D2)
    Destroys,      // a logged row whose reference drop destroys a resource (D4)
    GameBuffer,    // a draw from a vertex buffer the game built itself, whose memory it may rewrite without a Lock
    Oversize,      // a record over a quarter of the log
    Count
};

// The `d3d front:` line's counts, the game thread's (published at each Swap's drain for other threads to read).
struct FrontCounts {
    uint64_t calls = 0;                      // logged calls
    uint64_t call_bytes = 0;                 // their records' bytes
    uint64_t stores = 0;                     // store records
    uint64_t game_stores = 0;                // the game's stores into the snapshot range they carry
    uint64_t game_rows = 0;                  // game rows run at the call
    uint64_t syncs[size_t(SyncReason::Count)] = {};
    uint64_t drains = 0, drain_ns = 0;       // drains, and the game thread's time in them
    uint64_t room_waits = 0, room_ns = 0;    // waits for room in the log
    uint64_t mirror_mismatches = 0;          // drains after which the mirror was not the front's bindings
    uint64_t fast_locks = 0, fast_lock_ns = 0;   // Locks without a drain, and the time they waited for their draws
};

class FrontLog {
public:
    // `block` is the guest address of `bytes` (a power of two) of committed guest memory nothing else uses.
    FrontLog(FrontMode mode, xmem::GuestAddr block, uint32_t bytes, const FrontLogConfig& config);
    ~FrontLog();
    FrontLog(const FrontLog&) = delete;
    FrontLog& operator=(const FrontLog&) = delete;

    FrontMode mode() const { return mode_; }

    // ---- The game thread ----
    // The bindings as the calls logged so far leave them (spec M26-D4): what the game thread's writes depend on.
    Bindings& mirror() { return mirror_; }
    // A store of `size` bytes at `address` in the shadow region: marked, and copied from the game's region into a store
    // record ahead of the next call record (flush_stores).
    void mark_store(uint32_t address, uint32_t size);
    // Before a drain the front must see whole (front_drain): the marked stores' records.
    void flush_stores();
    // The bytes of a call record with `words` stack argument dwords and `capture[i]` bytes copied for argument i; 0 when
    // that is over a quarter of the log, which the caller then runs as a sync call.
    uint32_t call_bytes(uint32_t words, const uint32_t* capture) const {
        uint64_t bytes = kHeaderBytes + ((4ull * (1 + words) + 7) & ~7ull);
        for (uint32_t i = 0; i < words; ++i) bytes += (uint64_t(capture[i]) + 7) & ~7ull;
        return bytes > capacity_ / 4 ? 0 : uint32_t(bytes);
    }
    // A call record of `bytes` (call_bytes): `entry` run with ECX, EDX and the `words` stack argument dwords `args`;
    // `capture[i]` bytes of the guest memory argument i points at are copied into the record, and the argument made to
    // point at the copy (0: the argument as it is).
    void append_call(xkrnl::NativeEntry entry, uint32_t ecx, uint32_t edx, const uint32_t* args, uint32_t words,
                     const uint32_t* capture, uint32_t bytes);
    // Runs `entry` on the game thread after a drain, as inline mode runs it, then brings the mirror and the front's
    // view of the region up to what it left.
    void run_sync(xkrnl::GuestFrame& f, xkrnl::NativeEntry entry, SyncReason why);
    // run_sync's two halves, around a call made another way (a word invoker's, front_rows.h): the drain and the counts
    // (`entry` names the row in the sync tallies), then the mirror's and the front view's update.
    void begin_sync(xkrnl::NativeEntry entry, SyncReason why);
    void end_sync();
    // Waits until the front has run every record logged so far (thread), or runs them here (deferred).
    void drain();
    void count_game_row() { ++counts_.game_rows; }

    // ---- D3DVertexBuffer_Lock without a drain ----
    // A Lock is a sync row because the game writes the buffer next: the front must first have read it for every draw
    // logged before (it reads stream 0 where it lies, EffectStreamDraw), and the front's plan for the write (a freeze of
    // runs named in place, a wait for the GPU, resident_buffers.h) must run before the game writes. s94 put the Lock's
    // drains at 0.54 ms a frame of the game thread, three quarters of all drains. The plan is empty when the same buffer
    // was locked in this front frame or the one before (no draw since may name it in place: ResidentBuffers::may_name)
    // and no buffer memory was freed since (a new buffer at the same address starts with no history). Then the Lock
    // waits only until the front has run the last draw logged from the buffer, and the front's bookkeeping goes into the
    // log as a record.
    // After a logged draw from stream 0's buffer whose memory starts at `data`: the log position the front must reach.
    void note_stream_read(uint32_t data);
    // True when a Lock of the buffer at `data` may take the fast path; it has then waited for (thread) or run (deferred)
    // the draws logged from it. False: the Lock runs as a sync row.
    bool vertex_lock_without_drain(uint32_t data);
    // After every Lock of the buffer at `data`, either path: the game thread's history of it.
    void note_vertex_lock(uint32_t data);
    // The fast path's bookkeeping record: the front runs prepare_buffer_write for `data` in order.
    void append_lock_record(uint32_t data);
    // Must stay 0: fast-path Locks whose bookkeeping found a plan (a freeze or an earlier named frame) the game thread
    // did not wait for. Any thread.
    uint64_t fast_lock_faults() const { return fast_lock_faults_.load(std::memory_order_relaxed); }
    void count_fast_lock_fault() { fast_lock_faults_.fetch_add(1, std::memory_order_relaxed); }
    // Must stay 0 (spec M26-D4): records the front ran while front_replaying() was false, where it would make the
    // game's guest writes a second time.
    uint64_t unreplaying_runs() const { return unreplaying_runs_.load(std::memory_order_relaxed); }
    // The sync calls by the adapter they ran: a sync call is a drain, a pause of the pipeline, so the line names the
    // rows that make them. The game thread fills the slots; any thread reads them (each field its own atomic).
    struct SyncTally {
        std::atomic<uintptr_t> entry{0};
        std::atomic<uint64_t> count{0};
        std::atomic<uint64_t> drain_ns{0};   // the game thread's time in this row's drains (the wait for the front)
    };
    static constexpr size_t kSyncTallies = 24;
    const SyncTally* sync_tallies() const { return sync_tallies_; }

    // The counts as of the last publish (any thread), and the publish (the game thread, at each Swap's drain).
    FrontCounts published() const;
    void publish();
    // The front thread's own counts: records run and the times it slept (any thread; relaxed).
    uint64_t records_run() const { return records_run_.load(std::memory_order_relaxed); }

private:
    static constexpr uint32_t kHeaderBytes = 24;

    // Room for a record of `bytes` at the write position, with a wrap record first when it would cross the ring's
    // end: waits for (thread) or runs (deferred) the front until there is. Returns the offset to write the record at.
    // The common case (room, no wrap) is inline: out of line, the slow path's register saves were most of reserve's
    // 0.29 ms a frame (s98). It also hints the ring 256 bytes ahead for writing: the game thread's stores to fresh ring
    // lines, which the front's core held last, were about 40% of append_call's samples (s98).
    uint32_t reserve(uint32_t bytes) {
        const uint32_t at = uint32_t(write_ & (capacity_ - 1));
        if (bytes > capacity_ - at || write_ + bytes > room_end_) return reserve_slow(bytes);
#if defined(__GNUC__)
        __builtin_prefetch(host_ + ((at + 256) & (capacity_ - 1)), 1);
#endif
        return at;
    }
    uint32_t reserve_slow(uint32_t bytes);
    // Makes the records written so far visible to the front; `force` wakes it at once.
    void publish_records(bool force);
    // Runs the records from the front's position up to `end` (on the thread that runs the front).
    void run_records(uint64_t end);
    // The game thread: the front has run every record before `end` once this returns (thread mode waits, deferred mode
    // runs them here, as drain does for the whole log).
    void wait_for_front(uint64_t end);
    // The front thread's loop.
    static int thread_main(void* self);
    static void post(void* sem);
    static bool wait(void* sem, uint32_t timeout_us);

    FrontMode mode_;
    xmem::GuestAddr block_;
    uint8_t* host_;              // block_'s host address
    uint32_t capacity_;
    uint64_t write_ = 0;         // the game thread's position
    uint64_t room_end_ = 0;      // the write position the front's last-read progress leaves room up to
    uint32_t unpublished_ = 0;   // records written since the last check point (thread mode)
    uint64_t sync_write_ = 0;    // the write position at begin_sync (end_sync drains what the body logged)
    // The snapshot range's 8-byte chunks the game stored since the last call record or sync (mark_store).
    static constexpr uint32_t kStoreChunk = 8;
    static constexpr uint32_t kStoreChunks = uint32_t((kSnapshotBytes + kStoreChunk - 1) / kStoreChunk);
    uint32_t dirty_[(kStoreChunks + 31) / 32] = {};
    bool any_dirty_ = false;
    void drop_marked_stores();
    uint64_t run_ = 0;           // the front's position (deferred: the game thread's own; thread: the front thread's)
    Bindings mirror_;
    SyncTally sync_tallies_[kSyncTallies];
    FrontCounts counts_;
    std::atomic<uint64_t> published_[sizeof(FrontCounts) / sizeof(uint64_t)] = {};
    std::atomic<uint64_t> records_run_{0};
    std::atomic<uint64_t> unreplaying_runs_{0};
    std::atomic<uint64_t> fast_lock_faults_{0};
    // The fast Lock's state, the game thread's. The read positions are a direct-mapped table: a buffer whose slot
    // another took passes its position to evicted_end_, which every fast Lock then waits for too (never too little).
    struct ReadSlot {
        uint32_t data = 0;
        uint64_t end = 0;
    };
    static constexpr uint32_t kReadSlots = 512;
    ReadSlot read_slots_[kReadSlots];
    uint64_t evicted_end_ = 0;
    struct LockMark {
        uint64_t frame = 0;   // the front frame (frames_presented) at the Lock
        uint64_t frees = 0;   // ResidentBuffers::frees then
    };
    std::unordered_map<uint32_t, LockMark> locks_;
    uint64_t front_frame_ = 0;   // frames_presented and frees as of the last sync (the front was idle)
    uint64_t front_frees_ = 0;
    // Thread mode.
    xplat_semaphore* game_sem_ = nullptr;
    xplat_semaphore* front_sem_ = nullptr;
    std::unique_ptr<Handshake> handshake_;
    xplat_thread* thread_ = nullptr;
    bool may_spin_ = false;
    std::atomic<bool> thread_ready_{false};
};

// The log in deferred and thread mode once the device exists; null in inline mode and before (front_log.cpp).
FrontLog* active_front_log();
// Whether the calling thread is running the log: the front thread in thread mode, the game thread inside a deferred
// drain. A logged row's body then moves the front's state only: its guest writes were made at the call (spec M26-D4).
// Inline: the setters ask at every call.
extern bool g_deferred_running;
// PLANTED, tests only (spec M26-D7): a call record keeps each captured argument's pointer instead of copying its bytes,
// so the front reads them when it runs the record. tests/xd3d8/test_front_log.cpp shows the comparison then fails.
extern bool g_planted_uncaptured;
// Spec M27-D4: take_front and restore_front tell the log the front moves from thread `from` to thread `to` (thread ids,
// xplat_thread_current_id). A thread that gives the front to another has its snapshot stores held, not counted as
// foreign; when the front comes back to it, they are marked, so its next call carries them (overlap's update, whose
// stores serial order puts before the next job's draws).
void front_owner_changes(uint64_t from, uint64_t to);
inline bool front_replaying() {
    if (g_front_log_stack_high != 0) return on_front_log_thread();
    return g_deferred_running;
}
// Direct3D_CreateDevice's end: the log starts (deferred, thread) with the device's bindings and shadow region.
void start_front_log();
// Teardown (destroy_device): the front thread stops after the records logged.
void stop_front_log();

}  // namespace xd3d8::detail
