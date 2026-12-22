// From a handle (a gpu::Texture, Shader or Geometry address) to what the render thread keeps for it.
//
// std::unordered_map divides to find its bucket, and the Cortex-A9 has no hardware divide; several lookups a draw want
// a multiply and a shift instead. Open addressing with linear probing; removal shifts the following entries back.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace jet2::gxm {

template <class Value>
class PointerMap {
public:
    PointerMap() : slots_(64) {}

    Value* find(const void* key) const {
        for (size_t at = home(key);; at = (at + 1) & (slots_.size() - 1)) {
            if (slots_[at].key == key) return slots_[at].value.get();
            if (slots_[at].key == nullptr) return nullptr;
        }
    }

    // A new, default value for `key` (not null and not in the map).
    Value& insert(const void* key) {
        if ((count_ + 1) * 2 > slots_.size()) grow();
        size_t at = home(key);
        while (slots_[at].key != nullptr) at = (at + 1) & (slots_.size() - 1);
        slots_[at].key = key;
        slots_[at].value = std::make_unique<Value>();
        ++count_;
        return *slots_[at].value;
    }

    // Removes the key and returns its value, or null.
    std::unique_ptr<Value> take(const void* key) {
        size_t at = home(key);
        while (slots_[at].key != key) {
            if (slots_[at].key == nullptr) return nullptr;
            at = (at + 1) & (slots_.size() - 1);
        }
        std::unique_ptr<Value> value = std::move(slots_[at].value);
        --count_;
        // Close the gap: an entry that probed across it must move back into it.
        const size_t mask = slots_.size() - 1;
        size_t gap = at;
        for (size_t next = (at + 1) & mask; slots_[next].key != nullptr; next = (next + 1) & mask) {
            const size_t wanted = home(slots_[next].key);
            if (((next - wanted) & mask) < ((next - gap) & mask)) continue;
            slots_[gap].key = slots_[next].key;
            slots_[gap].value = std::move(slots_[next].value);
            gap = next;
        }
        slots_[gap].key = nullptr;
        slots_[gap].value.reset();
        return value;
    }

    size_t size() const { return count_; }
    template <class Function>
    void for_each(Function function) const {
        for (const Slot& slot : slots_)
            if (slot.key != nullptr) function(*slot.value);
    }

private:
    struct Slot {
        const void* key = nullptr;
        std::unique_ptr<Value> value;
    };
    size_t home(const void* key) const {
        const auto bits = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(key) >> 2);
        return static_cast<size_t>(bits * 0x9E3779B1u >> 16) & (slots_.size() - 1);
    }
    void grow() {
        std::vector<Slot> old(slots_.size() * 2);
        old.swap(slots_);
        for (Slot& slot : old) {
            if (slot.key == nullptr) continue;
            size_t at = home(slot.key);
            while (slots_[at].key != nullptr) at = (at + 1) & (slots_.size() - 1);
            slots_[at] = std::move(slot);
        }
    }

    std::vector<Slot> slots_;
    size_t count_ = 0;
};

}  // namespace jet2::gxm
