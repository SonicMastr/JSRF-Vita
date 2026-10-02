#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("paths resolve through \\?? links to a device, without regard to case (spec M2 §4.5)") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    CHECK(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_OBJECT_NAME_COLLISION);
    // XAPI writes the partition in lower case (string at 0x001E0C44).
    XString t("\\??\\T:"), tdata("\\Device\\Harddisk0\\partition1\\TDATA\\5345000A");
    REQUIRE(IoCreateSymbolicLink(t.get(), tdata.get()) == STATUS_SUCCESS);

    detail::Namespace& ns = detail::state().ns;
    detail::ResolvedPath r;
    REQUIRE(ns.resolve("\\??\\d:\\Media\\Sound.afs", r) == STATUS_SUCCESS);
    CHECK(r.device->name == "\\Device\\CdRom0");
    CHECK(r.relative == "Media\\Sound.afs");
    CHECK(ns.xbox_path(r) == "\\Device\\CdRom0\\Media\\Sound.afs");
    REQUIRE(ns.resolve("\\??\\T:\\save.dat", r) == STATUS_SUCCESS);
    CHECK(r.device->name == "\\Device\\Harddisk0\\Partition1");
    CHECK(r.relative == "TDATA\\5345000A\\save.dat");
    REQUIRE(ns.resolve("\\??\\D:", r) == STATUS_SUCCESS);   // the device root itself
    CHECK(r.relative.empty());

    CHECK(ns.resolve("\\??\\D:Media", r) == STATUS_OBJECT_PATH_NOT_FOUND);   // "D:Media" is not "D:" then "\Media"
    CHECK(ns.resolve("\\??\\D:\\..\\outside", r) == STATUS_OBJECT_NAME_INVALID);
    CHECK(ns.resolve("\\Device\\Harddisk0\\Partition2\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);   // ruling R6
    CHECK(ns.resolve("relative\\path", r) == STATUS_OBJECT_NAME_INVALID);

    CHECK(IoDeleteSymbolicLink(t.get()) == STATUS_SUCCESS);
    CHECK(ns.resolve("\\??\\T:\\save.dat", r) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(IoDeleteSymbolicLink(t.get()) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("NtOpenSymbolicLinkObject and NtQuerySymbolicLinkObject return a link's target") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    XPath link("\\??\\d:");
    HANDLE h = nullptr;
    REQUIRE(NtOpenSymbolicLinkObject(&h, link.get()) == STATUS_SUCCESS);
    char buffer[64];
    OBJECT_STRING target{0, sizeof buffer, buffer};
    ULONG length = 0;
    REQUIRE(NtQuerySymbolicLinkObject(h, &target, &length) == STATUS_SUCCESS);
    CHECK(std::string(target.Buffer, target.Length) == "\\Device\\CdRom0");
    CHECK(length == 14);
    char tiny[4];
    OBJECT_STRING small{0, sizeof tiny, tiny};
    CHECK(NtQuerySymbolicLinkObject(h, &small, &length) == STATUS_BUFFER_TOO_SMALL);
    CHECK(NtClose(h) == STATUS_SUCCESS);
    XPath missing("\\??\\Q:");
    CHECK(NtOpenSymbolicLinkObject(&h, missing.get()) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("HalDiskCachePartitionCount starts at 3 (spec M2 §4.5)") {
    KernelFixture f;
    uint32_t count = 0;
    std::memcpy(&count, f.kernel->data_export(40), 4);
    CHECK(count == 3);
}
