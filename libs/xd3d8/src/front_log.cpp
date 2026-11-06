// Spec M26: the call log (front_log.h).
#include "front_log.h"

#include <xkrnl/log.h>
#include <xmem/guest.h>

#include <algorithm>
#include <iterator>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "device.h"
#include "resident_buffers.h"
#include "guest_ptr.h"

namespace xd3d8 {
namespace detail {

bool g_deferred_running = false;
bool g_planted_uncaptured = false;

namespace {

FrontLogConfig g_config;           // set_front_log
std::unique_ptr<FrontLog> g_log;   // start_front_log, in deferred and thread mode
FrontLog* g_active = nullptr;      // g_log once it runs
std::vector<uint8_t> g_front_region;   // g_front_shadows' bytes

enum RecordKind : uint16_t { kCall = 1, kStore = 2, kWrap = 3 };

// A record's first 24 bytes (a wrap record has only the first 8: the ring's end may be 8 bytes away).
struct Header {
    uint16_t kind;
    uint16_t words;     // a call's stack argument dwords
    uint32_t bytes;     // the whole record, a multiple of 8
    uint32_t ecx;       // a call's ECX; a store's address
    uint32_t edx;       // a call's EDX; a store's size
    uint64_t entry;     // a call's adapter, as an integer
};
static_assert(sizeof(Header) == 24, "the record header is 24 bytes");

constexpr uint32_t kRegionBytes = kD3DGlobalsEnd - kD3DGlobalsBase;
// Publications: a check point (a release store and a full fence, a dmb each on the Cortex-A9) for every 64th record
// and at every drain, not for each of the ~10,000 records a heavy tick writes.
constexpr uint32_t kPublishEvery = 64;

uint32_t round8(uint64_t n) {
    return uint32_t((n + 7) & ~uint64_t(7));
}

[[noreturn]] void fail(const char* what) {
    std::fprintf(stderr, "xd3d8 front log: %s\n", what);
    std::fflush(stderr);
    std::abort();
}

// Whether the calling thread is the device's owner, the log's one producer (check_front_entry's stack range). A store
// from another thread is counted and not logged: inline mode has the same race with the front (its entry check counts
// such a thread's D3D calls as foreign).
bool on_owner_thread() {
    if (g_front_stack_high == 0) return true;
    const char probe = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&probe);
    return here >= g_front_stack_low && here < g_front_stack_high;
}
std::atomic<uint64_t> g_foreign_stores{0};

// Spec M27-D4: the snapshot stores of the thread that gave the front away (front_owner_changes), held by 8-byte chunk
// of the snapshot (the log's own store granule) until the front comes back to it. Only that thread reads and writes
// them: it holds while another thread owns the front and marks them once it owns the front again.
constexpr uint32_t kHeldChunks = uint32_t((kSnapshotBytes + 7) / 8);
std::atomic<uint64_t> g_holding_thread{0};   // 0: no thread's stores are held
uint32_t g_held[(kHeldChunks + 31) / 32] = {};
std::atomic<uint64_t> g_held_stores{0};

void hold_store(uint32_t address, uint32_t size) {
    const uint32_t first = (std::max(address, kSnapshotBegin) - kSnapshotBegin) / 8;
    const uint32_t last = uint32_t((std::min<uint64_t>(uint64_t(address) + size, kSnapshotEnd) - 1 - kSnapshotBegin) / 8);
    for (uint32_t chunk = first; chunk <= last; ++chunk) g_held[chunk / 32] |= 1u << (chunk % 32);
    g_held_stores.fetch_add(1, std::memory_order_relaxed);
}

void append_owner_store(uint32_t address, uint32_t size) {
    // The snapshot's range first: most stores (the dirty ORs, the stream and index shadows) lie outside it and need
    // nothing (append_store).
    if (address >= kSnapshotEnd || uint64_t(address) + size <= kSnapshotBegin || !g_active) return;
    if (on_owner_thread())
        g_active->mark_store(address, size);
    else if (g_holding_thread.load(std::memory_order_relaxed) == xplat_thread_current_id())
        hold_store(address, size);
    else
        g_foreign_stores.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

void front_owner_changes(uint64_t from, uint64_t to) {
    const uint64_t self = xplat_thread_current_id();
    if (to == self && g_holding_thread.load(std::memory_order_relaxed) == self) {
        // The front is this thread's again: its held stores are marked now, so its next call carries them (with the
        // bytes as they are then, as every marked store is).
        for (uint32_t chunk = 0; chunk < kHeldChunks; ++chunk)
            if (g_held[chunk / 32] >> (chunk % 32) & 1) {
                if (g_active) g_active->mark_store(kSnapshotBegin + chunk * 8, 8);
                g_held[chunk / 32] &= ~(1u << (chunk % 32));
            }
        g_holding_thread.store(0, std::memory_order_relaxed);
    }
    if (from == self && to != self) g_holding_thread.store(self, std::memory_order_relaxed);
}

namespace {

// The game's view writes (a row run on the game thread, a logged row's guest writes): each one a store record.
void on_game_write(DWORD address, DWORD size) {
    append_owner_store(address, size);
}

}  // namespace

FrontLog::FrontLog(FrontMode mode, xmem::GuestAddr block, uint32_t bytes, const FrontLogConfig& config)
    : mode_(mode), block_(block), capacity_(bytes), may_spin_(config.may_spin) {
    if (bytes < (64u << 10) || (bytes & (bytes - 1)) != 0) fail("the log's size must be a power of two of 64 KiB or more");
    host_ = xmem::host<uint8_t>(block);
    if (mode_ != FrontMode::Thread) return;
    game_sem_ = xplat_semaphore_create(0);
    front_sem_ = xplat_semaphore_create(0);
    if (!game_sem_ || !front_sem_) fail("cannot create the front thread's semaphores");
    // Handshake's "front" is the log's producer, the game thread; its "back" the front thread. A check point that is not
    // forced wakes a sleeping front thread once a sixteenth of the log is unread.
    // The front thread spins up to 200 us for its next records before it sleeps (with may_spin: CPU2 at 96, where only
    // the split worker runs at its level): each sleep costs the game thread a post, a system call (0.46 ms a frame at
    // 50 us, devkit session s84).
    handshake_ = std::make_unique<Handshake>(Waker{&FrontLog::post, &FrontLog::wait, game_sem_},
                                             Waker{&FrontLog::post, &FrontLog::wait, front_sem_},
                                             Handshake::Config{1000, 200, uint64_t(capacity_ / 16)});
    // The stack the front code had on the game thread is the launcher's; 512 KiB covers its deepest path (a draw's
    // texture bind and upload) with room to spare.
    thread_ = xplat_thread_create_placed(&FrontLog::thread_main, this, 512u << 10, "d3d front", config.placement);
    if (!thread_) fail("cannot create the front thread");
    // Its stack range is how shadows() and front_replaying() tell it (shadows.h): set before anything is logged.
    while (!thread_ready_.load(std::memory_order_acquire)) xplat_sleep_ns(100000);
}

FrontLog::~FrontLog() {
    if (handshake_) {
        drain();
        handshake_->stop();
        xplat_thread_join(thread_);
        g_front_log_stack_low = g_front_log_stack_high = 0;
        xplat_semaphore_destroy(game_sem_);
        xplat_semaphore_destroy(front_sem_);
    }
}

void FrontLog::post(void* sem) {
    xplat_semaphore_post(static_cast<xplat_semaphore*>(sem));
}

bool FrontLog::wait(void* sem, uint32_t timeout_us) {
    return xplat_semaphore_wait_timeout_ns(static_cast<xplat_semaphore*>(sem), uint64_t(timeout_us) * 1000) != 0;
}

int FrontLog::thread_main(void* p) {
    FrontLog* self = static_cast<FrontLog*>(p);
    uintptr_t low = 0, high = 0;
    if (!xplat_thread_host_stack_range(&low, &high)) fail("the front thread cannot tell its host stack");
    g_front_log_stack_low = low;
    g_front_log_stack_high = high;
    self->thread_ready_.store(true, std::memory_order_release);
    uint64_t seen = 0;
    for (;;) {
        seen = self->handshake_->back_wait_for(seen, self->may_spin_);
        if (self->run_ < seen)
            self->run_records(seen);
        else if (self->handshake_->stopped())
            return 0;
    }
}

uint32_t FrontLog::reserve_slow(uint32_t bytes) {
    uint32_t at = uint32_t(write_ & (capacity_ - 1));
    const uint32_t to_end = capacity_ - at;
    const uint64_t need = bytes > to_end ? uint64_t(to_end) + bytes : bytes;   // a wrap record first
    // The front's progress only grows, so the room it left last time we read it is still there: the progress line,
    // which the front thread writes after its records, is read again only when that room runs out (a read of it at
    // every record moved the line between the two cores: reserve was 1.96 ms a frame of the game thread, s83).
    if (write_ + need > room_end_) {
            room_end_ = (mode_ == FrontMode::Thread ? handshake_->progress() : run_) + capacity_;
        if (write_ + need > room_end_) {
            const uint64_t start = xplat_monotonic_ns();
            ++counts_.room_waits;
            if (mode_ == FrontMode::Thread) {
                handshake_->front_check_point(write_, true);
                handshake_->front_wait_until(write_ + need - capacity_);
            } else {
                drain();
            }
            counts_.room_ns += xplat_monotonic_ns() - start;
            room_end_ = (mode_ == FrontMode::Thread ? handshake_->progress() : run_) + capacity_;
        }
    }
    if (bytes > to_end) {
        const Header wrap{kWrap, 0, to_end, 0, 0, 0};
        std::memcpy(host_ + at, &wrap, 8);
        write_ += to_end;
        at = 0;
    }
    return at;
}

void FrontLog::publish_records(bool force) {
    if (mode_ != FrontMode::Thread) return;
    if (!force && ++unpublished_ < kPublishEvery) return;
    unpublished_ = 0;
    handshake_->front_check_point(write_, force);
}

void FrontLog::mark_store(uint32_t address, uint32_t size) {
    // Only the part the front reads: the draw snapshot's range (texture-stage and render-state slots, which render_state
    // and the stage reads also lie in). The dirty flags, the stream and index shadows and the rest the front only
    // writes (or_dirty's own read-modify-write), so the game's values of them need not reach its copy; most stores were
    // the setters' dirty ORs.
    const uint64_t low = std::max<uint64_t>(address, kSnapshotBegin);
    const uint64_t high = std::min<uint64_t>(uint64_t(address) + size, kSnapshotEnd);
    if (low >= high) return;
    // The front needs the bytes only as they are when it runs the next call: the store marks its 8-byte chunks, and
    // the next call record is preceded by one store record per run of marked chunks (flush_stores). s95 put the
    // per-store records and their joining at 0.75 ms a frame of the game thread, for about 4,250 stores a frame.
    // 32-bit arithmetic throughout: a 64-bit division here was a library call on the Vita's 32-bit ARM.
    const uint32_t first = uint32_t(low - kSnapshotBegin) / kStoreChunk;
    const uint32_t last = uint32_t(high - kSnapshotBegin - 1) / kStoreChunk;
    for (uint32_t c = first; c <= last; ++c) dirty_[c / 32] |= 1u << (c % 32);
    any_dirty_ = true;
    ++counts_.game_stores;
}

namespace {

// The index of the lowest set bit of a non-zero word.
inline uint32_t lowest_set_bit(uint32_t bits) {
#if defined(_MSC_VER)
    unsigned long index;
    _BitScanForward(&index, bits);
    return uint32_t(index);
#else
    return uint32_t(__builtin_ctz(bits));
#endif
}

}  // namespace

void FrontLog::flush_stores() {
    any_dirty_ = false;
    constexpr uint32_t kWords = uint32_t(std::size(dirty_));
    uint32_t c = 0;
    while (c < kStoreChunks) {
        // The next marked chunk at or after c, then the next unmarked one after it: a run, a few steps each.
        uint32_t w = c / 32;
        uint32_t bits = dirty_[w] & (~0u << (c % 32));
        while (bits == 0) {
            if (++w == kWords) {
                c = kStoreChunks;
                break;
            }
            bits = dirty_[w];
        }
        if (c == kStoreChunks) break;
        const uint32_t start = w * 32 + lowest_set_bit(bits);
        w = start / 32;
        uint32_t clear = ~dirty_[w] & (~0u << (start % 32));
        while (clear == 0 && ++w < kWords) clear = ~dirty_[w];
        const uint32_t end = std::min(clear == 0 ? kWords * 32 : w * 32 + lowest_set_bit(clear), kStoreChunks);
        const uint32_t low = kSnapshotBegin + start * kStoreChunk;
        const uint32_t n = std::min<uint32_t>(end * kStoreChunk, uint32_t(kSnapshotBytes)) - start * kStoreChunk;
        const uint32_t bytes = kHeaderBytes + round8(n);
        const uint32_t at = reserve(bytes);
        const Header h{kStore, 0, bytes, low, n, 0};
        std::memcpy(host_ + at, &h, sizeof h);
        std::memcpy(host_ + at + kHeaderBytes, g_shadows.base() + (low - kD3DGlobalsBase), n);
        write_ += bytes;
        ++counts_.stores;
        publish_records(false);
        c = end;
    }
    for (uint32_t& word : dirty_) word = 0;
}

void FrontLog::drop_marked_stores() {
    for (uint32_t& w : dirty_) w = 0;
    any_dirty_ = false;
}

void FrontLog::append_call(xkrnl::NativeEntry entry, uint32_t ecx, uint32_t edx, const uint32_t* args, uint32_t words,
                           const uint32_t* capture, uint32_t bytes) {
    if (any_dirty_) flush_stores();   // the stores made since the last call, ahead of this one
    const uint32_t at = reserve(bytes);
    uint8_t* record = host_ + at;
    const Header h{kCall, uint16_t(words), bytes, ecx, edx, uint64_t(reinterpret_cast<uintptr_t>(entry))};
    std::memcpy(record, &h, sizeof h);
    // The stack the adapter reads: a return-address word (the adapter skips it), then the arguments.
    const uint32_t zero = 0;
    std::memcpy(record + kHeaderBytes, &zero, 4);
    uint32_t copy_at = kHeaderBytes + round8(4ull * (1 + words));
    for (uint32_t i = 0; i < words; ++i) {
        uint32_t value = args[i];
        if (capture[i] != 0 && value != 0 && !g_planted_uncaptured) {
            std::memcpy(record + copy_at, xmem::host<const uint8_t>(value), capture[i]);
            value = block_ + at + copy_at;
            copy_at += round8(capture[i]);
        }
        std::memcpy(record + kHeaderBytes + 4 * (1 + i), &value, 4);
    }
    write_ += bytes;
    ++counts_.calls;
    counts_.call_bytes += bytes;
    publish_records(false);
}

void FrontLog::run_records(uint64_t end) {
    while (run_ < end) {
        const uint32_t at = uint32_t(run_ & (capacity_ - 1));
        Header h{};
        std::memcpy(&h, host_ + at, 8);
        if (h.kind == kCall) {
            std::memcpy(&h, host_ + at, sizeof h);
            xkrnl::GuestFrame f;
            f.ecx = h.ecx;
            f.edx = h.edx;
            f.esp = block_ + at + kHeaderBytes;
            if (!front_replaying())
                unreplaying_runs_.store(unreplaying_runs_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            reinterpret_cast<xkrnl::NativeEntry>(static_cast<uintptr_t>(h.entry))(f);
        } else if (h.kind == kStore) {
            std::memcpy(&h, host_ + at, sizeof h);
            std::memcpy(g_front_shadows.base() + (h.ecx - kD3DGlobalsBase), host_ + at + kHeaderBytes, h.edx);
        } else if (h.kind != kWrap) {
            fail("a damaged record");
        }
        run_ += h.bytes;
        records_run_.store(records_run_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        // A game thread waiting on the log sees each record's end (it may wait for room, not for all of them).
        if (handshake_ && handshake_->front_waiting()) handshake_->back_published(run_);
    }
    if (handshake_) handshake_->back_published(run_);
}

void FrontLog::drain() {
    const uint64_t start = xplat_monotonic_ns();
    ++counts_.drains;
    if (mode_ == FrontMode::Thread) {
        handshake_->front_check_point(write_, true);
        unpublished_ = 0;
        if (handshake_->progress() < write_) handshake_->front_wait_until(write_);
    } else {
        // The game thread runs the log as the front: the front's view of the region, and the logged rows' bodies
        // moving the front's state only.
        g_deferred_running = true;
        g_game_thread_view = &g_front_shadows;
        run_records(write_);
        g_game_thread_view = &g_shadows;
        g_deferred_running = false;
    }
    counts_.drain_ns += xplat_monotonic_ns() - start;
}

// Spec M26-D4's invariant, checked at every drain: once the front has run every call, the game thread's mirror is the
// front's bindings. The first field that differs is logged (a diagnostic of a call one side saw and the other did not).
bool check_mirror(const Bindings& mirror, const Bindings& front, xkrnl::NativeEntry entry, bool report) {
    const char* field = nullptr;
    uint32_t index = 0, mine = 0, theirs = 0;
    for (uint32_t i = 0; i < 4 && !field; ++i)
        if (mirror.textures[i] != front.textures[i]) {
            field = "texture", index = i, mine = guest_address(mirror.textures[i]), theirs = guest_address(front.textures[i]);
        } else if (mirror.texture_format_bits[i] != front.texture_format_bits[i]) {
            field = "format bits", index = i, mine = mirror.texture_format_bits[i], theirs = front.texture_format_bits[i];
        }
    for (uint32_t i = 0; i < 16 && !field; ++i)
        if (mirror.streams[i].buffer != front.streams[i].buffer || mirror.streams[i].stride != front.streams[i].stride) {
            field = "stream", index = i, mine = guest_address(mirror.streams[i].buffer), theirs = guest_address(front.streams[i].buffer);
        }
    if (!field && mirror.indices != front.indices)
        field = "indices", mine = guest_address(mirror.indices), theirs = guest_address(front.indices);
    if (!field && mirror.pixel_shader != front.pixel_shader)
        field = "pixel shader", mine = mirror.pixel_shader, theirs = front.pixel_shader;
    if (!field && mirror.pixel_shader_flags != front.pixel_shader_flags)
        field = "pixel shader flags", mine = mirror.pixel_shader_flags, theirs = front.pixel_shader_flags;
    if (!field) return true;
    if (!report) return false;
    const char* row = "?";
    for (const xkrnl::XdkReplacement& r : replacements())
        if (r.native == entry) row = r.name;
    xkrnl::log(xkrnl::LogLevel::Warn, "d3d front: the mirror's %s %u is 0x%08X, the front's 0x%08X, at the drain before %s",
               field, unsigned(index), unsigned(mine), unsigned(theirs), row);
    return false;
}

void FrontLog::run_sync(xkrnl::GuestFrame& f, xkrnl::NativeEntry entry, SyncReason why) {
    begin_sync(entry, why);
    entry(f);
    end_sync();
}

void FrontLog::begin_sync(xkrnl::NativeEntry entry, SyncReason why) {
    const uint64_t drained_ns = counts_.drain_ns;
    drain();
    const uint64_t waited_ns = counts_.drain_ns - drained_ns;
    sync_write_ = write_;
    if (Device* d = current_device())
        if (!check_mirror(mirror_, d->state, entry, counts_.mirror_mismatches < 20)) ++counts_.mirror_mismatches;
    ++counts_.syncs[size_t(why)];
    const uintptr_t key = reinterpret_cast<uintptr_t>(entry);
    for (SyncTally& t : sync_tallies_) {
        const uintptr_t held = t.entry.load(std::memory_order_relaxed);
        if (held != key && held != 0) continue;
        if (held == 0) t.entry.store(key, std::memory_order_relaxed);
        t.count.store(t.count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        t.drain_ns.store(t.drain_ns.load(std::memory_order_relaxed) + waited_ns, std::memory_order_relaxed);
        break;
    }
}

void FrontLog::end_sync() {
    // The body may have logged store records (SetRenderTarget, Reset and the multisample modes write the region), and a
    // check point or a room wait may have published them: the front would then apply them while the copy below writes
    // the same view. Drain them first (sync rows are a few a frame), so the front is idle during the copy.
    if (write_ != sync_write_) drain();
    // The call may have moved the front's bindings, and wrote the game's region through the game's view (logged). The
    // mirror takes the front's bindings, and the front's view the region: the store records the call logged, which the
    // front runs after this, write the same bytes again.
    if (Device* d = current_device()) {
        static_cast<Bindings&>(mirror_) = static_cast<const Bindings&>(d->state);
        // The fast Lock's view of the front, read while it is idle: the frame Swap moved and the frees a destroy made.
        front_frame_ = d->frames_presented;
        front_frees_ = d->resident_buffers.frees;
    }
    std::memcpy(g_front_shadows.base(), g_shadows.base(), kRegionBytes);
    drop_marked_stores();   // the copy above holds them
}

void FrontLog::wait_for_front(uint64_t end) {
    if (end <= (mode_ == FrontMode::Thread ? handshake_->progress() : run_)) return;
    if (mode_ == FrontMode::Thread) {
        // Everything written so far becomes visible (the front may be asleep with records it has not seen), then the
        // wait ends as soon as the front's progress passes `end`.
        handshake_->front_check_point(write_, true);
        unpublished_ = 0;
        handshake_->front_wait_until(end);
    } else {
        g_deferred_running = true;
        g_game_thread_view = &g_front_shadows;
        run_records(end);
        g_game_thread_view = &g_shadows;
        g_deferred_running = false;
    }
}

void FrontLog::note_stream_read(uint32_t data) {
    // Fibonacci hashing of the 16-byte-aligned address into 512 slots.
    ReadSlot& slot = read_slots_[((data >> 4) * 2654435761u) >> 23];
    if (slot.data != data && slot.data != 0) evicted_end_ = std::max(evicted_end_, slot.end);
    slot.data = data;
    slot.end = write_;
}

bool FrontLog::vertex_lock_without_drain(uint32_t data) {
    const auto mark = locks_.find(data);
    if (mark == locks_.end() || front_frame_ >= mark->second.frame + ResidentBuffers::kQuietFrames ||
        mark->second.frees != front_frees_)
        return false;
    const ReadSlot& slot = read_slots_[((data >> 4) * 2654435761u) >> 23];
    const uint64_t end = std::max(slot.data == data ? slot.end : 0, evicted_end_);
    const uint64_t start = xplat_monotonic_ns();
    wait_for_front(end);
    ++counts_.fast_locks;
    counts_.fast_lock_ns += xplat_monotonic_ns() - start;
    return true;
}

void FrontLog::note_vertex_lock(uint32_t data) {
    locks_[data] = LockMark{front_frame_, front_frees_};
}

namespace {

// The fast Lock's record, run by the front in order: the bookkeeping D3DVertexBuffer_Lock's body does (the buffer counts
// as locked in this frame), whose plan must be empty (FrontLog::vertex_lock_without_drain).
void run_lock_record(xkrnl::GuestFrame& f) {
    const uint32_t data = *xmem::host<const uint32_t>(f.esp + 4);
    if (Device* d = current_device())
        if (prepare_buffer_write(*d, data, false) && g_log) g_log->count_fast_lock_fault();
}

}  // namespace

void FrontLog::append_lock_record(uint32_t data) {
    const uint32_t capture[1] = {0};
    append_call(&run_lock_record, 0, 0, &data, 1, capture, call_bytes(1, capture));
}

void FrontLog::publish() {
    const uint64_t* fields = reinterpret_cast<const uint64_t*>(&counts_);
    for (size_t i = 0; i < std::size(published_); ++i) published_[i].store(fields[i], std::memory_order_relaxed);
}

FrontCounts FrontLog::published() const {
    FrontCounts c;
    uint64_t* fields = reinterpret_cast<uint64_t*>(&c);
    for (size_t i = 0; i < std::size(published_); ++i) fields[i] = published_[i].load(std::memory_order_relaxed);
    return c;
}

FrontLog* active_front_log() {
    return g_active;
}

void start_front_log() {
    if (g_config.mode == FrontMode::Inline || g_log) return;
    // The front's view starts as the region the device made, the mirror as its bindings.
    g_front_region.assign(g_shadows.base(), g_shadows.base() + kRegionBytes);
    g_front_shadows.attach(g_front_region.data());
    g_log = std::make_unique<FrontLog>(g_config.mode, g_config.block, g_config.bytes, g_config);
    static_cast<Bindings&>(g_log->mirror()) = static_cast<const Bindings&>(device().state);
    g_shadows.set_on_write(&on_game_write);
    g_active = g_log.get();
    uintptr_t game_low = 0, game_high = 0;
    xplat_thread_host_stack_range(&game_low, &game_high);
    xkrnl::log(xkrnl::LogLevel::Info,
               "d3d front: %s, a log of %u KiB at 0x%08X (spec M26); front thread stack 0x%llX-0x%llX, game thread "
               "stack 0x%llX-0x%llX",
               g_config.mode == FrontMode::Thread ? "thread" : "deferred", unsigned(g_config.bytes >> 10),
               unsigned(g_config.block), (unsigned long long)g_front_log_stack_low,
               (unsigned long long)g_front_log_stack_high, (unsigned long long)game_low, (unsigned long long)game_high);
}

void stop_front_log() {
    g_shadows.set_on_write(nullptr);
    g_active = nullptr;
    g_log.reset();
}

}  // namespace detail

void set_front_log(const FrontLogConfig& config) {
    detail::g_config = config;
}

FrontMode front_mode() {
    return detail::g_config.mode;
}

void front_shadow_store(uint32_t address, uint32_t size) {
    detail::append_owner_store(address, size);
}

void front_drain() {
    // The log has one producer, the game thread (the device's owner): another thread's call (a loader's header setter)
    // waits for nothing, as in inline mode, where it would run beside the game thread's D3D calls too.
    if (detail::g_active && detail::on_front_thread()) {
        detail::g_active->flush_stores();   // the stores no call has carried yet: the front sees everything
        detail::g_active->drain();
    }
}

std::string front_log_line() {
    if (!detail::g_log) return {};
    const detail::FrontCounts c = detail::g_log->published();
    using detail::SyncReason;
    char line[640];
    std::snprintf(line, sizeof line,
                  "d3d front: %s, calls %" PRIu64 " (%.2f MiB), stores %" PRIu64 " (from %" PRIu64 " game stores), game rows %" PRIu64
                  ", syncs %" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 " (row/destroys/game buffer/oversize), drains %" PRIu64
                  " (%.2f ms), room waits %" PRIu64 " (%.2f ms), records run %" PRIu64 " (%" PRIu64
                  " outside a replay), mirror mismatches %" PRIu64 ", fast locks %" PRIu64 " (%.2f ms), fast-lock faults %" PRIu64
                  ", stores held across a draw job %" PRIu64 ", stores off the game thread %" PRIu64,
                  detail::g_config.mode == FrontMode::Thread ? "thread" : "deferred", c.calls,
                  double(c.call_bytes) / (1024.0 * 1024.0), c.stores, c.game_stores, c.game_rows, c.syncs[size_t(SyncReason::Row)],
                  c.syncs[size_t(SyncReason::Destroys)], c.syncs[size_t(SyncReason::GameBuffer)],
                  c.syncs[size_t(SyncReason::Oversize)], c.drains, double(c.drain_ns) / 1e6, c.room_waits,
                  double(c.room_ns) / 1e6, detail::g_log->records_run(),
                  detail::g_log->unreplaying_runs(), c.mirror_mismatches, c.fast_locks, double(c.fast_lock_ns) / 1e6,
                  detail::g_log->fast_lock_faults(), detail::g_held_stores.load(std::memory_order_relaxed), detail::g_foreign_stores.load(std::memory_order_relaxed));
    std::string out = line;
    // The rows that made the most sync calls (each is a drain).
    struct Row {
        uint64_t count, drain_ns;
        std::string name;
    };
    std::vector<Row> rows;
    const detail::FrontLog::SyncTally* tallies = detail::g_log->sync_tallies();
    for (size_t i = 0; i < detail::FrontLog::kSyncTallies; ++i) {
        const uintptr_t entry = tallies[i].entry.load(std::memory_order_relaxed);
        for (const xkrnl::XdkReplacement& r : replacements())
            if (entry != 0 && reinterpret_cast<uintptr_t>(r.native) == entry)
                rows.push_back({tallies[i].count.load(std::memory_order_relaxed),
                                tallies[i].drain_ns.load(std::memory_order_relaxed), r.name});
    }
    // By the time the game thread waited in them, the most first: the line names where the pipeline pauses.
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.drain_ns != b.drain_ns ? a.drain_ns > b.drain_ns : a.count > b.count;
    });
    out += "; sync rows (calls, drain time):";
    char time[32];
    for (size_t i = 0; i < rows.size() && i < 8; ++i) {
        std::snprintf(time, sizeof time, " (%.2f ms)", double(rows[i].drain_ns) / 1e6);
        out += " " + rows[i].name + " " + std::to_string(rows[i].count) + time;
    }
    return out;
}

}  // namespace xd3d8
