#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("handles are multiples of 4, carry the object's type, and closing frees the object") {
    KernelFixture f;
    detail::KernelState& k = detail::state();
    auto* event_type = static_cast<OBJECT_TYPE*>(f.kernel->data_export(16));    // ExEventObjectType
    auto* thread_type = static_cast<OBJECT_TYPE*>(f.kernel->data_export(259));  // PsThreadObjectType
    REQUIRE(event_type != nullptr);
    REQUIRE(thread_type != nullptr);
    const size_t pool_before = k.pool.bytes_in_use();

    HANDLE h = 0;
    REQUIRE(NtCreateEvent(g(&h), nullptr, NotificationEvent, TRUE) == STATUS_SUCCESS);
    CHECK(h != 0);
    CHECK(h % 4 == 0);
    CHECK(k.ob.open_handles() == 1);

    PVOID body = 0;
    REQUIRE(ObReferenceObjectByHandle(h, test_support::GuestBlock::ptr(event_type), g(&body)) == STATUS_SUCCESS);
    const OBJECT_HEADER* header = detail::ObjectManager::header_of(xmem::host<const void>(body));
    CHECK(header->PointerCount == 2);   // the handle's reference and ours
    CHECK(header->HandleCount == 1);
    CHECK(header->Type.get() == event_type);
    CHECK(xmem::host<const uint8_t>(body) - reinterpret_cast<const uint8_t*>(header) == sizeof(OBJECT_HEADER));
    CHECK(xmem::host<KEVENT>(body)->Header.SignalState == 1);
    CHECK(body < 0x80000000u);

    PVOID wrong = 0x1234;   // overwritten with null on failure
    CHECK(ObReferenceObjectByHandle(h, test_support::GuestBlock::ptr(thread_type), g(&wrong)) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(wrong == 0);
    ObfDereferenceObject(body);
    CHECK(header->PointerCount == 1);

    CHECK(NtClose(h) == STATUS_SUCCESS);
    CHECK(NtClose(h) == STATUS_INVALID_HANDLE);
    CHECK(ObReferenceObjectByHandle(h, nullptr, g(&body)) == STATUS_INVALID_HANDLE);
    CHECK(ObReferenceObjectByHandle(HANDLE(6), nullptr, g(&body)) == STATUS_INVALID_HANDLE);
    CHECK(k.ob.open_handles() == 0);
    CHECK(k.pool.bytes_in_use() == pool_before);   // the object's memory went back to the pool
}

TEST_CASE("an object stays alive after its handle is closed while a reference remains") {
    KernelFixture f;
    detail::KernelState& k = detail::state();
    detail::current_thread();   // the waits below adopt this thread: let that allocation happen before measuring
    HANDLE h = 0;
    REQUIRE(NtCreateEvent(g(&h), nullptr, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
    PVOID body = 0;
    REQUIRE(ObReferenceObjectByHandle(h, nullptr, g(&body)) == STATUS_SUCCESS);
    const size_t pool_with_event = k.pool.bytes_in_use();
    const OBJECT_HEADER* header = detail::ObjectManager::header_of(xmem::host<const void>(body));
    REQUIRE(NtClose(h) == STATUS_SUCCESS);
    // Our reference keeps the object: the handle's reference is gone, the memory is not.
    CHECK(header->PointerCount == 1);
    CHECK(header->HandleCount == 0);
    CHECK(k.pool.bytes_in_use() == pool_with_event);
    // Still usable through the pointer: signal it and wait on it.
    CHECK(KeSetEvent(xmem::GuestPtr<KEVENT>::at(body), 0, FALSE) == 0);
    LARGE_INTEGER zero{0};
    CHECK(KeWaitForSingleObject(body, 0, kKernelMode, FALSE, g(&zero)) == STATUS_WAIT_0);
    ObfDereferenceObject(body);
    CHECK(k.pool.bytes_in_use() < pool_with_event);   // the last reference went: the memory was freed
}

TEST_CASE("named events are not supported yet (spec M2 §4.5)") {
    KernelFixture f;
    XString name("\\BaseNamedObjects\\test");
    OBJECT_ATTRIBUTES attributes{0, name.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h = 0;
    CHECK(NtCreateEvent(g(&h), g(&attributes), NotificationEvent, FALSE) == STATUS_NOT_IMPLEMENTED);
    CHECK(h == 0);
}

TEST_CASE("data exports are kernel-owned storage below 2 GB (spec M2 §4.4)") {
    KernelFixture f;
    void* event_type = f.kernel->data_export(16);
    void* thread_type = f.kernel->data_export(259);
    void* tick = f.kernel->data_export(156);   // KeTickCount
    CHECK(event_type != thread_type);
    REQUIRE(tick != nullptr);
    CHECK(*static_cast<uint32_t*>(tick) == 0);
    CHECK(f.kernel->data_export(156) == tick);   // the same storage every time
    CHECK(xmem::guest(tick) < 0x80000000u);
    CHECK(f.kernel->data_export(187) == nullptr);   // NtClose is a function
    CHECK(f.kernel->data_export(5) == nullptr);     // not imported
}
