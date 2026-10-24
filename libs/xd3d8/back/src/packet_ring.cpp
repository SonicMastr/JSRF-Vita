#include "xd3d8_back/packet_ring.h"

#include <cstdio>
#include <cstdlib>

namespace xd3d8::detail {
namespace {

constexpr size_t round_up(size_t value, size_t unit) { return (value + unit - 1) / unit * unit; }

}  // namespace

PacketRing::PacketRing(size_t capacity_bytes) : capacity_(capacity_bytes) {
    if (capacity_bytes < 4 * kPacketUnit || (capacity_bytes & (capacity_bytes - 1)) != 0) {
        // %llu, not %zu: the Vita's newlib printf has no C99 length modifiers on this branch (recorder.cpp).
        std::fprintf(stderr, "xd3d8: a packet ring of %llu bytes (a power of two of at least 64 is needed)\n",
                     static_cast<unsigned long long>(capacity_bytes));
        std::abort();
    }
    storage_.reset(new uint8_t[capacity_bytes]);
}

size_t PacketRing::packet_bytes(size_t body_bytes, size_t payload_bytes) {
    return sizeof(PacketHeader) + round_up(body_bytes, kPacketUnit) + round_up(payload_bytes, kPacketUnit);
}

void* PacketRing::begin_raw(uint16_t type, size_t body_bytes, size_t payload_bytes, uint8_t*& payload) {
    const size_t bytes = packet_bytes(body_bytes, payload_bytes);
    if (open_ || type == kPaddingPacket || !fits_ever(bytes)) return nullptr;
    // A packet that would cross the ring's end starts at its start instead, after a padding packet over the tail. The
    // tail is a whole number of units, so a padding header always fits.
    const size_t offset = size_t(write_ & (capacity_ - 1));
    const size_t padding = offset + bytes > capacity_ ? capacity_ - offset : 0;
    // The consumer's frees, before their bytes are reused: the producer's own copy first, and the shared line only when
    // the copy says the packet does not fit (an acquire load, so the consumer's reads of the freed bytes come first).
    if (write_ + padding + bytes - read_seen_ > capacity_) {
        read_seen_ = read_.load(std::memory_order_acquire);
        if (write_ + padding + bytes - read_seen_ > capacity_) return nullptr;
    }
    if (padding != 0) {
        PacketHeader pad;
        pad.type = kPaddingPacket;
        pad.bytes = uint32_t(padding);
        pad.sequence = produced_;
        ::new (at(write_)) PacketHeader(pad);
        write_ += padding;
    }
    PacketHeader header;
    header.type = type;
    header.bytes = uint32_t(bytes);
    header.sequence = produced_;
    uint8_t* start = at(write_);
    ::new (start) PacketHeader(header);
    begun_ = write_;
    open_ = true;
    payload = start + sizeof(PacketHeader) + round_up(body_bytes, kPacketUnit);
    return start + sizeof(PacketHeader);
}

void PacketRing::commit() {
    if (!open_) return;
    const auto* header = reinterpret_cast<const PacketHeader*>(at(begun_));
    write_ = begun_ + header->bytes;
    ++produced_;
    open_ = false;
}

void PacketRing::publish() {
    published_.store(write_, std::memory_order_release);
}

size_t PacketRing::free_bytes() const {
    return capacity_ - size_t(write_ - read_.load(std::memory_order_acquire));
}

const PacketHeader* PacketRing::peek() {
    if (has_peeked_) return reinterpret_cast<const PacketHeader*>(at(peeked_));
    // The producer's publication: the consumer's own copy first, and the shared line only when the copy has nothing
    // left (an acquire load, so the packets' bytes are visible before they are read).
    if (read_own_ >= published_seen_) published_seen_ = published_.load(std::memory_order_acquire);
    while (read_own_ < published_seen_) {
        const auto* header = reinterpret_cast<const PacketHeader*>(at(read_own_));
        if (header->type == kPaddingPacket) {
            read_own_ += header->bytes;
            read_.store(read_own_, std::memory_order_release);
            read_flushed_ = read_own_;
            continue;
        }
        peeked_ = read_own_;
        has_peeked_ = true;
        return header;
    }
    return nullptr;
}

void PacketRing::release() {
    if (!has_peeked_) return;
    const auto* header = reinterpret_cast<const PacketHeader*>(at(peeked_));
    has_peeked_ = false;
    read_own_ = peeked_ + header->bytes;
    consumed_own_ += 1;
    consumed_.store(consumed_own_, std::memory_order_release);
    read_.store(read_own_, std::memory_order_release);
    read_flushed_ = read_own_;
}

void PacketRing::release_deferred() {
    if (!has_peeked_) return;
    const auto* header = reinterpret_cast<const PacketHeader*>(at(peeked_));
    has_peeked_ = false;
    read_own_ = peeked_ + header->bytes;
    consumed_own_ += 1;
}

void PacketRing::flush_released() {
    if (read_own_ == read_flushed_) return;
    // The count first, then the position with release ordering: a producer that sees the freed bytes sees the count too.
    consumed_.store(consumed_own_, std::memory_order_relaxed);
    read_.store(read_own_, std::memory_order_release);
    read_flushed_ = read_own_;
}

}  // namespace xd3d8::detail
