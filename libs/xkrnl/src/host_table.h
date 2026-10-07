#pragma once
#include <memory>
#include <mutex>
#include <unordered_map>

namespace xkrnl::detail {

// The host state of a guest-visible object, kept off the guest record (spec M14-D4). The record in the pool has the
// same size on every host; the host state (strings, host files, containers) lives here, keyed by the record's
// address, so the pool's layout never depends on `sizeof` of a host type. Thread-safe.
template <typename T>
class HostTable {
public:
    // A new, value-initialized entry for `record`, replacing any entry left there.
    T& add(const void* record) {
        std::lock_guard<std::mutex> guard(lock_);
        std::unique_ptr<T>& slot = entries_[record];
        slot = std::make_unique<T>();
        return *slot;
    }
    // The entry for `record`, or nullptr if it has none.
    T* find(const void* record) const {
        std::lock_guard<std::mutex> guard(lock_);
        const auto it = entries_.find(record);
        return it == entries_.end() ? nullptr : it->second.get();
    }
    // Takes the entry for `record` out of the table (nullptr if it has none); the caller destroys it.
    std::unique_ptr<T> remove(const void* record) {
        std::lock_guard<std::mutex> guard(lock_);
        const auto it = entries_.find(record);
        if (it == entries_.end()) return nullptr;
        std::unique_ptr<T> entry = std::move(it->second);
        entries_.erase(it);
        return entry;
    }

private:
    mutable std::mutex lock_;
    std::unordered_map<const void*, std::unique_ptr<T>> entries_;
};

}  // namespace xkrnl::detail
