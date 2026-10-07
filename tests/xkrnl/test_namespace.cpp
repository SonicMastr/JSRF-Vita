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
    CHECK(ns.resolve("\\Device\\Harddisk0\\Partition2\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);   // spec M2 §4.5: Partition2 is not mapped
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
    HANDLE h = 0;
    REQUIRE(NtOpenSymbolicLinkObject(g(&h), link.get()) == STATUS_SUCCESS);
    char* buffer = static_cast<char*>(f.block.bytes(64));
    OBJECT_STRING target{0, 64, test_support::GuestBlock::ptr(buffer)};
    ULONG length = 0;
    REQUIRE(NtQuerySymbolicLinkObject(h, g(&target), g(&length)) == STATUS_SUCCESS);
    CHECK(std::string(target.Buffer.get(), target.Length) == "\\Device\\CdRom0");
    CHECK(length == 14);
    char* tiny = static_cast<char*>(f.block.bytes(4));
    OBJECT_STRING small{0, 4, test_support::GuestBlock::ptr(tiny)};
    CHECK(NtQuerySymbolicLinkObject(h, g(&small), g(&length)) == STATUS_BUFFER_TOO_SMALL);
    CHECK(NtClose(h) == STATUS_SUCCESS);
    XPath missing("\\??\\Q:");
    CHECK(NtOpenSymbolicLinkObject(g(&h), missing.get()) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("name components that could leave the device's folder or reach a host object are invalid") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0"), e("\\??\\E:"), hdd("\\Device\\Harddisk0\\Partition1");
    XString z("\\??\\Z:"), escaping("\\Device\\CdRom0\\..\\..");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    REQUIRE(IoCreateSymbolicLink(e.get(), hdd.get()) == STATUS_SUCCESS);
    REQUIRE(IoCreateSymbolicLink(z.get(), escaping.get()) == STATUS_SUCCESS);

    detail::Namespace& ns = detail::state().ns;
    detail::ResolvedPath r;
    for (const char* bad : {"\\??\\D:\\Media/../../x",       // '/' separates components on a Windows host
                            "\\??\\E:\\../../x",
                            "\\??\\Z:\\x",                     // a link target that climbs out
                            "\\??\\E:\\save.dat:stream",       // an NTFS alternate data stream
                            "\\??\\E:\\NUL", "\\??\\E:\\nul.txt", "\\??\\E:\\Con", "\\??\\E:\\dir\\COM1",
                            "\\??\\E:\\lpt9.log", "\\??\\E:\\aux ", "\\??\\E:\\PRN",
                            "\\??\\E:\\a*b", "\\??\\E:\\what?", "\\??\\E:\\a|b", "\\??\\E:\\...",
                            "\\??\\E:\\x\\..\\y"}) {
        CHECK_MESSAGE(ns.resolve(bad, r) == STATUS_OBJECT_NAME_INVALID, bad);
    }
    // Names that only look like those are fine.
    for (const char* good : {"\\??\\E:\\nullable.txt", "\\??\\E:\\console", "\\??\\E:\\com10", "\\??\\E:\\a.b.c",
                             "\\??\\E:\\save.dat", "\\??\\E:\\.\\x"}) {
        CHECK_MESSAGE(ns.resolve(good, r) == STATUS_SUCCESS, good);
    }
}

TEST_CASE("a device name with no trailing backslash is the raw volume; with one, its root directory (spec M2 §4.5)") {
    KernelFixture f;
    XString z("\\??\\Z:"), cache("\\Device\\Harddisk0\\Partition3");
    REQUIRE(IoCreateSymbolicLink(z.get(), cache.get()) == STATUS_SUCCESS);
    detail::Namespace& ns = detail::state().ns;
    detail::ResolvedPath r;
    for (const char* raw : {"\\Device\\Harddisk0\\Partition3", "\\device\\harddisk0\\PARTITION3", "\\??\\Z:",
                            "\\Device\\CdRom0"}) {
        REQUIRE_MESSAGE(ns.resolve(raw, r) == STATUS_SUCCESS, raw);
        CHECK_MESSAGE(r.raw_volume, raw);
        CHECK_MESSAGE(r.relative.empty(), raw);
    }
    for (const char* directory : {"\\Device\\Harddisk0\\Partition3\\", "\\??\\Z:\\", "\\Device\\Harddisk0\\Partition3\\x"}) {
        REQUIRE_MESSAGE(ns.resolve(directory, r) == STATUS_SUCCESS, directory);
        CHECK_MESSAGE(!r.raw_volume, directory);
    }
    // Partition 0 is the whole disk: raw access only.
    REQUIRE(ns.resolve("\\Device\\Harddisk0\\Partition0", r) == STATUS_SUCCESS);
    CHECK(r.raw_volume);
    CHECK(r.device->raw_only);
    CHECK(ns.resolve("\\Device\\Harddisk0\\Partition0\\", r) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(ns.resolve("\\Device\\Harddisk0\\Partition0\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);
}

TEST_CASE("a device whose host folder is not configured is not mapped") {
    Config none;   // data_dir and userdata_dir are empty
    detail::Namespace nothing(none);
    detail::ResolvedPath r;
    CHECK(nothing.resolve("\\Device\\CdRom0\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(nothing.resolve("\\Device\\Harddisk0\\Partition1\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(nothing.resolve("\\Device\\Harddisk0\\Partition3\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);

    Config disc_only;
    disc_only.data_dir = "somewhere";
    detail::Namespace partial(disc_only);
    CHECK(partial.resolve("\\Device\\CdRom0\\x", r) == STATUS_SUCCESS);
    CHECK(partial.resolve("\\Device\\Harddisk0\\Partition1\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);
}

TEST_CASE("HalDiskCachePartitionCount starts at 3 (spec M2 §4.5)") {
    KernelFixture f;
    uint32_t count = 0;
    std::memcpy(&count, f.kernel->data_export(40), 4);
    CHECK(count == 3);
}
