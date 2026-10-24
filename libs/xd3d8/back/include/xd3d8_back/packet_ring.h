#pragma once
// The Direct3D recorder's packet ring (spec M18-D4.2): one ring of packets, single producer (the front) and single
// consumer (the back), in call order, in cached memory, fixed in size when it is made. The C++17 standard library only,
// so the portable check builds it with GCC and Clang and for ARM (plan Task T4.5); it knows nothing of what the packets
// mean (packets.h).
//
// Layout. Every packet starts with a PacketHeader and takes a whole number of 16-byte units: header, body, payload. A
// packet never straddles the ring's end: when the next one does not fit before the end, a Padding packet fills the tail
// and the packet starts at the ring's start. Positions are byte counts that only grow (the offset in the ring is the
// position modulo the capacity), so "full" and "empty" never look alike.
//
// Order. The producer writes packets (begin, fill, commit) and makes everything committed visible with publish(), a
// release store of its position; the consumer's peek() is an acquire load of it, so a published packet's bytes are
// visible to the consumer before it sees the packet. release() gives the bytes back with a release store of the
// consumer's position, which the producer reads with an acquire load before it reuses them.
//
// Cache lines. In `thread` mode the producer and the consumer run on different cores, so what each writes lives on
// cache lines of its own (kCacheLine), and each keeps a private copy of the other's position, which it reloads only
// when the copy says there is no room (the producer) or no packet (the consumer). A stale copy only ever understates
// the other side's progress, so it can make a begin or a peek look again, never reuse a byte too early or read one too
// soon. Before, every begin loaded the consumer's position and every release stored it, on the line that also held the
// producer's own fields: two cross-core line transfers a packet, and heavy sends about 5,200 packets a tick (spec
// M18-D4.6 "Cache lines"; the front-cost audit's item 4).
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <utility>

namespace xd3d8::detail {

// The cache line of both of the recorder's targets: the Cortex-A9's L1 and L2 lines, and x86's, are 64 bytes. Fields that
// two threads write go on lines of their own (alignas(kCacheLine)), so neither thread's stores take the other's line.
// std::hardware_destructive_interference_size says the same where it exists, but GCC warns wherever it is used
// (-Winterference-size), because its value may differ between compiler options.
constexpr size_t kCacheLine = 64;

// MSVC warns (C4324, level 4) that a struct was padded because of an alignment specifier; here the padding is the
// point. The warning is restored at the end of this header.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

struct PacketHeader {
    uint16_t type = 0;
    uint16_t flags = 0;
    uint32_t bytes = 0;      // the whole packet, header included: a multiple of kPacketUnit
    uint64_t sequence = 0;   // packets committed before this one
};
static_assert(sizeof(PacketHeader) == 16, "a header is one unit");

// The Padding packet's type: the producer writes it, the consumer skips it, and neither shows it to the caller.
constexpr uint16_t kPaddingPacket = 0;

class PacketRing {
public:
    static constexpr size_t kPacketUnit = 16;

    // `capacity_bytes`: a power of two, at least 4 units.
    explicit PacketRing(size_t capacity_bytes);
    PacketRing(const PacketRing&) = delete;
    PacketRing& operator=(const PacketRing&) = delete;

    size_t capacity() const { return capacity_; }
    // The bytes a packet of this body and payload takes in the ring, header included.
    static size_t packet_bytes(size_t body_bytes, size_t payload_bytes);
    // Whether a packet of `bytes` (packet_bytes) can ever be written: at most half the ring, so it fits, padding included,
    // once the ring is empty. A larger one never waits for room (spec M18-D4.2, the oversize path).
    bool fits_ever(size_t bytes) const { return bytes <= capacity_ / 2; }

    // ---- The producer ----
    // Begins a packet of `type` (not kPaddingPacket) whose body takes `body_bytes` and whose payload `payload_bytes`, and
    // returns its body's address (aligned to a unit), with `payload` set to the payload's, right after the body. Null
    // when it does not fit now; nothing is then written. The packet becomes the consumer's at commit() and publish().
    void* begin_raw(uint16_t type, size_t body_bytes, size_t payload_bytes, uint8_t*& payload);
    // The same for a Body, constructed in place from `args`.
    template <typename Body, typename... Args>
    Body* begin(uint16_t type, size_t payload_bytes, uint8_t*& payload, Args&&... args) {
        static_assert(alignof(Body) <= kPacketUnit, "a body is aligned to a unit");
        void* at = begin_raw(type, sizeof(Body), payload_bytes, payload);
        return at ? ::new (at) Body(std::forward<Args>(args)...) : nullptr;
    }
    // Ends the packet begin returned; it is visible to the consumer after the next publish().
    void commit();
    // Makes every committed packet visible (a release store).
    void publish();
    // The bytes begin could take now without wrapping (for the room waits' tests and statistics).
    size_t free_bytes() const;
    // Packets committed so far (the next packet's sequence number), and committed bytes not yet published.
    uint64_t produced() const { return produced_; }
    // Bytes committed so far: where the next packet starts (the producer's own). Positions only grow.
    uint64_t write_position() const { return write_; }
    bool unpublished() const { return write_ != published_.load(std::memory_order_relaxed); }

    // ---- The consumer ----
    // The next published packet that is not padding, or null when there is none. Valid until release().
    const PacketHeader* peek();
    // The body of `header` (from peek): right after the header.
    static void* body(const PacketHeader* header) {
        return const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(header) + sizeof(PacketHeader));
    }
    // Gives back the packet peek returned (the caller has destroyed its body).
    void release();
    // Batched release (spec M22-D1, the recorder trim): release() stores two shared words with release ordering (a dmb
    // each on the Cortex-A9) for every packet. release_deferred() gives the packet back to the consumer's own copy only,
    // and flush_released() publishes everything given back so far with one pair of stores. The producer sees a stale
    // read_ meanwhile, which only understates the free room (begin_raw reloads it when its copy says there is none), so
    // the consumer must flush before it waits for more packets and while the producer waits for room (back_loop does).
    void release_deferred();
    void flush_released();
    // The consumer's own position (bytes released to itself, flushed or not): the consumer thread only.
    uint64_t own_read_position() const { return read_own_; }
    // Packets released so far.
    uint64_t consumed() const { return consumed_.load(std::memory_order_acquire); }
    // Bytes released so far, padding included: the consumer's position. Any thread.
    uint64_t read_position() const { return read_.load(std::memory_order_acquire); }

    // Any thread: whether every published packet has been released.
    bool empty() const {
        return read_.load(std::memory_order_acquire) == published_.load(std::memory_order_acquire);
    }

private:
    uint8_t* at(uint64_t position) { return storage_.get() + (position & (capacity_ - 1)); }

    const size_t capacity_;
    std::unique_ptr<uint8_t[]> storage_;
    // The producer's own line: where the next packet starts, where the packet being written started, and the consumer's
    // position as of the producer's last look (read_seen_ <= read_).
    alignas(kCacheLine) uint64_t write_ = 0;
    uint64_t begun_ = 0;
    uint64_t produced_ = 0;
    uint64_t read_seen_ = 0;
    bool open_ = false;
    // The consumer's own line: its position, the packet peek returned, and the producer's publication as of the
    // consumer's last look (published_seen_ <= published_).
    alignas(kCacheLine) uint64_t read_own_ = 0;
    uint64_t peeked_ = 0;
    uint64_t published_seen_ = 0;
    uint64_t read_flushed_ = 0;      // the last value stored to read_
    uint64_t consumed_own_ = 0;      // packets released, flushed or not
    bool has_peeked_ = false;
    // What each side publishes, each on a line of its own.
    alignas(kCacheLine) std::atomic<uint64_t> published_{0};   // the producer's release store (publish)
    alignas(kCacheLine) std::atomic<uint64_t> read_{0};        // the consumer's release store: bytes before it are free
    std::atomic<uint64_t> consumed_{0};                        // packets released (the consumer's, beside read_)
};

}  // namespace xd3d8::detail

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
