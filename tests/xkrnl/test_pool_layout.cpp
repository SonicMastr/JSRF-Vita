// The pool's layout does not depend on the host (spec M14-D4): every block the kernel hands out for a guest-visible
// object has an Xbox size, so x86 and x64 builds lay the pool out the same way and the game's pool addresses match
// across hosts. The expected sizes are worked by hand from the Xbox structures; a block sized by `sizeof` of a host
// object would differ between the two presets, and between them and these numbers.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>

#include <cstddef>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"
#include "thread_context.h"

using namespace xkrnl;

namespace {

size_t pool_in_use() {
    return detail::state().pool.bytes_in_use();
}

}  // namespace

TEST_CASE("the kernel's pool blocks have Xbox sizes on every host (spec M14-D4)") {
    KernelFixture f;

    // A thread: its fake KPCR (0x1000), its thread object (OBJECT_HEADER 0x10 + KTHREAD 0x1000) and its TLS area
    // (0x14 + 16 spare bytes = 0x24, rounded up to 0x30). The host state (ThreadContext) is not in the pool.
    size_t before = pool_in_use();
    detail::ThreadContext* t = detail::state().threads.create(0x14);
    REQUIRE(t != nullptr);
    CHECK(pool_in_use() - before == 0x1000 + 0x1010 + 0x30);

    // An event: OBJECT_HEADER 0x10 + KEVENT 0x10.
    before = pool_in_use();
    HANDLE event = 0;
    REQUIRE(NtCreateEvent(g(&event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    CHECK(pool_in_use() - before == 0x20);

    // A file: OBJECT_HEADER 0x10 + the 4-byte placeholder body, rounded up to 0x20. The path, the host file and the
    // directory scan are host state.
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    write_host_file(f.root / "data" / "Media" / "Test.bin", "0123456789");
    XPath path("\\??\\D:\\Media\\Test.bin");
    before = pool_in_use();
    HANDLE file = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&file), GENERIC_READ | SYNCHRONIZE, path.get(), g(&iosb), FILE_SHARE_READ,
                       FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(pool_in_use() - before == 0x20);

    // A symbolic link object: the same 0x20; its target string is host state.
    XPath link("\\??\\d:");
    before = pool_in_use();
    HANDLE link_handle = 0;
    REQUIRE(NtOpenSymbolicLinkObject(g(&link_handle), link.get()) == STATUS_SUCCESS);
    CHECK(pool_in_use() - before == 0x20);

    // Closing gives every block back.
    CHECK(NtClose(link_handle) == STATUS_SUCCESS);
    CHECK(NtClose(file) == STATUS_SUCCESS);
    CHECK(NtClose(event) == STATUS_SUCCESS);
    before = pool_in_use();
    detail::state().threads.destroy(t);
    CHECK(before - pool_in_use() == 0x1000 + 0x1010 + 0x30);
}
