#pragma once
#include <xmem/guest.h>

#include <memory>
#include <mutex>
#include <unordered_map>

namespace xkrnl {

// The host state of a guest-visible object, kept off its guest record (spec M14-D4). The record in guest memory has
// the same size on every host; the host state (strings, host files, containers) lives here, keyed by the record's
// guest address, so a pool or arena layout never depends on `sizeof` of a host type. The kernel's File and
// SymbolicLink objects use it, and so do the libraries' objects the game holds (shader records, DirectSound objects
// and buffers). Thread-safe.
template <typename T>
class HostTable {
public:
    // A new, value-initialized entry for `record`, replacing (and destroying) any entry left there. The reference is used
    // after the lock is released, which is safe because only the record's creator knows its address until it hands it
    // out: add the entry before publishing the record.
    T& add(xmem::GuestAddr record) {
        std::lock_guard<std::mutex> guard(lock_);
        std::unique_ptr<T>& slot = entries_[record];
        slot = std::make_unique<T>();
        return *slot;
    }
    // The entry for `record`, or nullptr if it has none.
    T* find(xmem::GuestAddr record) const {
        std::lock_guard<std::mutex> guard(lock_);
        const auto it = entries_.find(record);
        return it == entries_.end() ? nullptr : it->second.get();
    }
    // Takes the entry for `record` out of the table (nullptr if it has none); the caller destroys it.
    std::unique_ptr<T> remove(xmem::GuestAddr record) {
        std::lock_guard<std::mutex> guard(lock_);
        const auto it = entries_.find(record);
        if (it == entries_.end()) return nullptr;
        std::unique_ptr<T> entry = std::move(it->second);
        entries_.erase(it);
        return entry;
    }
    // Drops every entry (a library's teardown between tests).
    void clear() {
        std::lock_guard<std::mutex> guard(lock_);
        entries_.clear();
    }

private:
    mutable std::mutex lock_;
    std::unordered_map<xmem::GuestAddr, std::unique_ptr<T>> entries_;
};

}  // namespace xkrnl
