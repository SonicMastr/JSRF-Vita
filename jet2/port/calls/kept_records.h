// The device thread's copy of one object's records (spec M73, repeat.h): taken between KeepBegin and KeepEnd, and
// played again for a Repeat. The ring's memory is reused, so they are copied. Device thread only.
#pragma once

#include <stdint.h>
#include <string.h>

#include "records.h"
#include "sizes.h"

namespace jet2::calls {

// The objects that compared unlike the kept one (the check mode), for the game thread's line (replay.cpp).
uint32_t differing_objects();

class KeptRecords {
public:
    static constexpr uint32_t kBytes = 8 * 1024;   // a few draws of one object; more is not kept (repeat.cpp)

    bool open() const { return open_; }

    void begin(bool compare) {
        open_ = true;
        compare_ = compare;
        differs_ = false;
        if (compare)
            at_ = 0;
        else
            size_ = 0;
    }

    // A record played between KeepBegin and KeepEnd: copied, or compared with the copy.
    void add(const RecordHeader& record) {
        if (compare_) {
            compare_with_kept(record);
            return;
        }
        if (size_ + record.size > kBytes) {   // never for a keep the game thread accepts
            open_ = false;
            size_ = 0;
            return;
        }
        memcpy(memory_ + size_, &record, record.size);
        size_ += record.size;
    }

    // True when a comparing keep found a difference.
    bool end() {
        if (!open_) return false;
        open_ = false;
        return compare_ && (differs_ || at_ != size_);
    }

    void clear() {
        open_ = false;
        size_ = 0;
    }

    // Calls `play(record)` for each kept record, in order.
    template <class Play>
    void for_each(Play play) const {
        for (uint32_t at = 0; at < size_;) {
            const RecordHeader& record = *reinterpret_cast<const RecordHeader*>(memory_ + at);
            play(record);
            at += record.size;
        }
    }

private:
    void compare_with_kept(const RecordHeader& record) {
        if (differs_) return;
        if (at_ >= size_) {
            differs_ = true;
            return;
        }
        const RecordHeader& kept = *reinterpret_cast<const RecordHeader*>(memory_ + at_);
        differs_ = !same(kept, record);
        at_ += kept.size;
    }

    template <class Record>
    static const Record& as(const RecordHeader& header) {
        return reinterpret_cast<const Record&>(header);
    }
    static bool same_tail(const RecordHeader& a, const RecordHeader& b, size_t fixed) {
        return memcmp(reinterpret_cast<const uint8_t*>(&a) + fixed, reinterpret_cast<const uint8_t*>(&b) + fixed,
                      a.size - fixed) == 0;
    }

    // Field by field: a record's padding bytes are not what it says. A world matrix is what a repeat replaces.
    static bool same(const RecordHeader& a, const RecordHeader& b) {
        if (a.type != b.type || a.size != b.size) return false;
        switch (static_cast<RecordType>(a.type)) {
        case RecordType::kStateRuns:
            return same_tail(a, b, sizeof(StateRuns));
        case RecordType::kSetTransform:
            return as<SetTransform>(a).state == as<SetTransform>(b).state &&
                   (as<SetTransform>(a).state == kWorldState || same_tail(a, b, sizeof(SetTransform)));
        case RecordType::kSetMaterial:
            return as<SetMaterial>(a).bytes == as<SetMaterial>(b).bytes && same_tail(a, b, sizeof(SetMaterial));
        case RecordType::kDrawMesh: {
            const DrawMesh &x = as<DrawMesh>(a), &y = as<DrawMesh>(b);
            return x.type == y.type && x.count == y.count && x.at == y.at && x.caller == y.caller &&
                   x.vertices == y.vertices && x.stride == y.stride && x.indices == y.indices;
        }
        case RecordType::kDrawVertices: {
            const DrawVertices &x = as<DrawVertices>(a), &y = as<DrawVertices>(b);
            return x.type == y.type && x.first == y.first && x.count == y.count && x.caller == y.caller;
        }
        case RecordType::kDrawIndexedVertices: {
            const DrawIndexedVertices &x = as<DrawIndexedVertices>(a), &y = as<DrawIndexedVertices>(b);
            return x.type == y.type && x.count == y.count && x.indices == y.indices && x.caller == y.caller;
        }
        case RecordType::kSetTexture:
            return as<SetTexture>(a).stage == as<SetTexture>(b).stage &&
                   as<SetTexture>(a).texture == as<SetTexture>(b).texture;
        case RecordType::kSetStreamSource: {
            const SetStreamSource &x = as<SetStreamSource>(a), &y = as<SetStreamSource>(b);
            return x.stream == y.stream && x.buffer == y.buffer && x.stride == y.stride;
        }
        case RecordType::kSetIndices:
            return as<SetIndices>(a).indices == as<SetIndices>(b).indices &&
                   as<SetIndices>(a).base == as<SetIndices>(b).base;
        case RecordType::kSetVertexShader:
            return as<SetVertexShader>(a).handle == as<SetVertexShader>(b).handle;
        default:
            return false;   // no other kind is kept
        }
    }

    bool open_ = false, compare_ = false, differs_ = false;
    uint32_t size_ = 0, at_ = 0;
    alignas(4) uint8_t memory_[kBytes];
};

}  // namespace jet2::calls
