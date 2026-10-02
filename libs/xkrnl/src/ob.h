#pragma once
#include <cstddef>
#include <mutex>
#include <vector>

#include "low_pool.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// Host-side description of an object type (spec M2 §4.1). `guest` is the OBJECT_TYPE the guest sees; its address
// is the type's identity, which ObReferenceObjectByHandle compares.
struct ObjectType {
    OBJECT_TYPE* guest = nullptr;
    const char* name = "";
    // Runs when the last pointer reference goes away, before the memory is freed. May be null.
    void (*destroy)(void* body) = nullptr;
};

// The pseudo-handle NtCurrentThread() returns: (HANDLE)-2 in the XDK.
inline HANDLE current_thread_handle() {
    return reinterpret_cast<HANDLE>(intptr_t(-2));
}

// Objects and handles (spec M2 §4.1). Every object is an OBJECT_HEADER followed by its body, allocated in the low
// pool. Callers deal in body pointers, as the Xbox kernel does. Handles are multiples of 4: handle / 4 - 1 indexes
// the table. Each handle holds one pointer reference. Thread-safe.
class ObjectManager {
public:
    explicit ObjectManager(LowPool& pool);
    // Closes every handle still open, so objects with host resources run their destroy procedures: a File object
    // holds an OS file handle, which on Windows keeps the file locked until it is closed. Objects that are only
    // referenced by pointer (no handle) are not destroyed; their memory goes with the pool.
    ~ObjectManager();
    ObjectManager(const ObjectManager&) = delete;
    ObjectManager& operator=(const ObjectManager&) = delete;

    // The built-in types (spec M2 §4.1 "Types"). The guest sees event_type and thread_type through the ExEventObjectType and
    // PsThreadObjectType data exports.
    ObjectType event_type, thread_type, file_type, symbolic_link_type;

    // A new object with `body_size` zeroed body bytes and one pointer reference, which the caller owns. nullptr if
    // the pool is full.
    void* create(const ObjectType& type, size_t body_size);
    // Adds a handle for `body`: one more handle and one more pointer reference.
    NTSTATUS insert_handle(void* body, HANDLE* out);
    // On success adds a pointer reference the caller must drop with dereference(). A null `type` accepts any type.
    NTSTATUS reference_by_handle(HANDLE handle, const OBJECT_TYPE* type, void** body);
    void reference(void* body);
    // Drops a pointer reference; dropping the last one destroys the object.
    void dereference(void* body);
    NTSTATUS close(HANDLE handle);
    // The ObjectType of `body`, or nullptr if its OBJECT_TYPE is not one of ours.
    const ObjectType* type_of(const void* body) const;
    static OBJECT_HEADER* header_of(const void* body);
    size_t open_handles() const;

private:
    // The slot for `handle`, or SIZE_MAX if it cannot be one of ours. Call with lock_ held.
    size_t slot_of(HANDLE handle) const;

    LowPool& pool_;
    mutable std::mutex lock_;
    std::vector<void*> handles_;   // body per slot; nullptr = free slot
};

}  // namespace xkrnl::detail
