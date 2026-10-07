#include "ob.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {

ObjectManager::ObjectManager(LowPool& pool) : pool_(pool) {
    // The pool tags are the Xbox kernel's ('Even', 'Thre', ...), stored little-endian. Only the addresses matter to
    // the guest, but the tags make the type objects easy to spot in a memory dump.
    auto make_type = [this](ObjectType& t, const char* name, ULONG tag) {
        t.guest = static_cast<OBJECT_TYPE*>(pool_.alloc(sizeof(OBJECT_TYPE)));
        if (!t.guest) {
            std::fprintf(stderr, "xkrnl: no pool memory for the %s type object\n", name);
            std::abort();
        }
        t.guest->PoolTag = tag;
        t.name = name;
    };
    make_type(event_type, "Event", 0x6E657645);                // 'Even'
    make_type(thread_type, "Thread", 0x65726854);              // 'Thre'
    make_type(file_type, "File", 0x656C6946);                  // 'File'
    make_type(symbolic_link_type, "SymbolicLink", 0x626D7953); // 'Symb'
}

ObjectManager::~ObjectManager() {
    for (size_t slot = 0; slot < handles_.size(); ++slot) close(HANDLE((slot + 1) * 4));
}

OBJECT_HEADER* ObjectManager::header_of(const void* body) {
    auto* bytes = const_cast<uint8_t*>(static_cast<const uint8_t*>(body));
    return reinterpret_cast<OBJECT_HEADER*>(bytes - sizeof(OBJECT_HEADER));
}

void* ObjectManager::create(const ObjectType& type, size_t body_size) {
    auto* memory = static_cast<uint8_t*>(pool_.alloc(sizeof(OBJECT_HEADER) + body_size));
    if (!memory) return nullptr;
    auto* header = reinterpret_cast<OBJECT_HEADER*>(memory);
    header->PointerCount = 1;
    header->HandleCount = 0;
    header->Type = xmem::GuestPtr<OBJECT_TYPE>::from(type.guest);
    header->Flags = 0;
    return memory + sizeof(OBJECT_HEADER);
}

size_t ObjectManager::slot_of(HANDLE handle) const {
    const uint32_t value = handle;
    if (value == 0 || value % 4 != 0) return SIZE_MAX;
    const size_t slot = value / 4 - 1;
    return slot < handles_.size() ? slot : SIZE_MAX;
}

NTSTATUS ObjectManager::insert_handle(void* body, HANDLE* out) {
    if (!out) return STATUS_INVALID_PARAMETER;
    std::lock_guard<std::mutex> guard(lock_);
    size_t slot = 0;
    while (slot < handles_.size() && handles_[slot]) ++slot;
    if (slot == handles_.size()) handles_.push_back(nullptr);
    handles_[slot] = body;
    OBJECT_HEADER* header = header_of(body);
    ++header->HandleCount;
    ++header->PointerCount;
    *out = HANDLE((slot + 1) * 4);
    return STATUS_SUCCESS;
}

NTSTATUS ObjectManager::reference_by_handle(HANDLE handle, const OBJECT_TYPE* type, void** body) {
    *body = nullptr;
    if (handle == current_thread_handle()) {
        // NtCurrentThread(): the calling thread's own object. It is not in the handle table.
        void* self = current_thread().kthread;
        if (type && type != thread_type.guest) return STATUS_OBJECT_TYPE_MISMATCH;
        reference(self);
        *body = self;
        return STATUS_SUCCESS;
    }
    std::lock_guard<std::mutex> guard(lock_);
    const size_t slot = slot_of(handle);
    if (slot == SIZE_MAX || !handles_[slot]) return STATUS_INVALID_HANDLE;
    void* found = handles_[slot];
    OBJECT_HEADER* header = header_of(found);
    if (type && header->Type.get() != type) return STATUS_OBJECT_TYPE_MISMATCH;
    ++header->PointerCount;
    *body = found;
    return STATUS_SUCCESS;
}

void ObjectManager::reference(void* body) {
    std::lock_guard<std::mutex> guard(lock_);
    ++header_of(body)->PointerCount;
}

void ObjectManager::dereference(void* body) {
    OBJECT_HEADER* header = header_of(body);
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (--header->PointerCount > 0) return;
    }
    // That was the last reference, so nothing else can reach the object. It is destroyed outside the lock, because
    // a destroy procedure may drop references to other objects.
    const ObjectType* type = type_of(body);
    if (type && type->destroy) type->destroy(body);
    pool_.free(header);
}

NTSTATUS ObjectManager::close(HANDLE handle) {
    void* body = nullptr;
    {
        std::lock_guard<std::mutex> guard(lock_);
        const size_t slot = slot_of(handle);
        if (slot == SIZE_MAX || !handles_[slot]) return STATUS_INVALID_HANDLE;
        body = handles_[slot];
        handles_[slot] = nullptr;
        --header_of(body)->HandleCount;
    }
    dereference(body);   // the reference the handle held
    return STATUS_SUCCESS;
}

const ObjectType* ObjectManager::type_of(const void* body) const {
    const OBJECT_TYPE* t = header_of(body)->Type.get();
    for (const ObjectType* known : {&event_type, &thread_type, &file_type, &symbolic_link_type}) {
        if (known->guest == t) return known;
    }
    return nullptr;
}

size_t ObjectManager::open_handles() const {
    std::lock_guard<std::mutex> guard(lock_);
    size_t n = 0;
    for (const void* body : handles_) n += body != nullptr;
    return n;
}

}  // namespace detail

NTSTATUS XBOXAPI NtClose(HANDLE Handle) {
    return detail::state().ob.close(Handle);
}

NTSTATUS XBOXAPI ObReferenceObjectByHandle(HANDLE Handle, xmem::GuestPtr<OBJECT_TYPE> ObjectType,
                                           xmem::GuestPtr<PVOID> ReturnedObject) {
    void* body = nullptr;
    const NTSTATUS status = detail::state().ob.reference_by_handle(Handle, ObjectType.get(), &body);
    *ReturnedObject = body ? xmem::guest(body) : 0;   // null on failure, like the Xbox kernel
    return status;
}

void XFASTCALL ObfDereferenceObject(PVOID Object) {
    detail::state().ob.dereference(xmem::host<void>(Object));
}

}  // namespace xkrnl
