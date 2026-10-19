#pragma once
// The back's messages to the front (spec M18-D4.1 "Logging", D4.4): what the back says and what it gives back, in
// `thread` mode, where the recorder may take neither the kernel's warned-set lock nor the log's mutex. Two fixed tables,
// reserved when made, that only the back writes:
//   - a once-set of (function, value) pairs, so a repeated warning costs one lookup and posts nothing;
//   - a ring of messages, single producer (the back) and single consumer (the front), which the front empties at each
//     Swap and each of its waits and hands to xkrnl::warn_once and xkrnl::log on its own thread, so the kernel's own set
//     still removes duplicates. A retired VertexShaderState goes back the same way and the front frees it.
// A full ring or once-set drops the message and counts it; a retired state is never dropped: it waits in a small
// overflow the back keeps until a slot frees. The C++17 standard library only.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/vertex_shader_state.h"

namespace xd3d8::detail {

class BackMessages {
public:
    static constexpr size_t kTextBytes = 160;
    struct Message {
        enum class Kind : uint8_t { Warn, Info, Retire };
        Kind kind = Kind::Info;
        const char* function = nullptr;   // a string with static storage (warn_once's names are literals)
        uint32_t value = 0;
        char text[kTextBytes] = {};       // the message, cut at kTextBytes - 1 bytes
        VertexShaderState* retired = nullptr;   // Kind::Retire: the front frees it
    };

    // `once_slots` and `ring_slots`: 1,024 and 256 in the recorder (spec M18-D4.1), fixed for the run.
    BackMessages(size_t once_slots, size_t ring_slots);
    ~BackMessages();
    BackMessages(const BackMessages&) = delete;
    BackMessages& operator=(const BackMessages&) = delete;

    // ---- The back ----
    // A BackLog that posts here.
    BackLog log();
    void warn_once(const char* function, uint32_t value, const char* message);
    void info(const char* message);
    // Gives a retired shader's state back to the front.
    void post_retire(std::unique_ptr<VertexShaderState> state);

    // ---- The front ----
    // Hands every posted message to `deliver(const Message&)`, in order, and frees every retired state after handing
    // it over. Returns how many it delivered.
    template <typename Fn>
    size_t drain(Fn&& deliver) {
        size_t delivered = 0;
        const uint64_t head = head_.load(std::memory_order_acquire);
        uint64_t tail = tail_.load(std::memory_order_relaxed);
        for (; tail != head; ++tail) {
            Message& m = ring_[tail % ring_.size()];
            deliver(static_cast<const Message&>(m));
            if (m.kind == Message::Kind::Retire) {
                delete m.retired;
                m.retired = nullptr;
            }
            ++delivered;
        }
        tail_.store(tail, std::memory_order_release);
        return delivered;
    }

    // Messages dropped because the ring or the once-set was full.
    uint64_t drops() const { return drops_.load(std::memory_order_relaxed); }

private:
    // The slot the next message goes into, or null when the ring is full (the back).
    Message* claim();
    void publish();
    // Moves retired states that waited for a slot into the ring (the back, at every post).
    void flush_overflow();

    std::vector<Message> ring_;
    std::atomic<uint64_t> head_{0};   // messages posted (the back's release store)
    std::atomic<uint64_t> tail_{0};   // messages delivered (the front's release store)
    struct OnceSlot {
        const char* function = nullptr;
        uint32_t value = 0;
    };
    std::vector<OnceSlot> once_;      // open addressing; function == nullptr: empty
    size_t once_used_ = 0;
    std::vector<VertexShaderState*> overflow_;   // retired states waiting for a slot (reserved)
    std::atomic<uint64_t> drops_{0};
};

}  // namespace xd3d8::detail
