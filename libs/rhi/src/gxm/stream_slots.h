#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace rhi::gxm {

enum class CompletionStage { Vertex, Fragment };
struct StreamLease {
    uint32_t slot = 0;
    uint64_t generation = 0;
    uint32_t notification = 0;
};
struct StreamRange { size_t offset = 0, size = 0; };

// Render-thread-only bookkeeping for a persistently mapped pool (M16-D8).
// One notification address per slot/stage prevents another scene's completion
// from making an older scene appear idle. Allocation never grows the pool.
class StreamSlots {
public:
    StreamSlots(uint32_t count, size_t slot_bytes, CompletionStage stage);
    bool acquire(StreamLease& lease);
    std::optional<StreamRange> allocate(const StreamLease& lease, size_t bytes, size_t alignment);
    bool submit(const StreamLease& lease);
    std::optional<size_t> remaining(const StreamLease& lease) const;
    bool abort(const StreamLease& lease); // Only work not yet submitted can be cancelled.
    void observe(uint32_t slot, CompletionStage stage, uint32_t notification);
    std::optional<StreamLease> pending(uint32_t slot) const;
    uint32_t count() const { return static_cast<uint32_t>(slots_.size()); }
    size_t capacity() const { return slots_.size() * slot_bytes_; }

private:
    enum class State { Free, Writing, Submitted };
    struct Slot {
        State state = State::Free;
        uint64_t generation = 0;
        uint32_t notification = 0;
        size_t used = 0;
    };
    Slot* writing(const StreamLease& lease);
    std::vector<Slot> slots_;
    size_t slot_bytes_;
    CompletionStage stage_;
    uint32_t cursor_ = 0;
};

} // namespace rhi::gxm
