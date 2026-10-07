#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include "kernel_fixture.h"

using namespace xkrnl;

// XeLoadSection / XeUnloadSection: the host maps every XBE section at start-up (M1), so loading only counts users.
// Ghidra: XAPI's FUN_0014B72B (0x0014B72B) pushes the section handle, calls XeLoadSection and, on success, returns
// the section's VirtualAddress ([handle + 4]); FUN_0014B74C (0x0014B74C) calls XeUnloadSection.

TEST_CASE("XeLoadSection counts references on the section header and succeeds") {
    KernelFixture f;
    XBE_SECTION_HEADER section{};
    section.VirtualAddress = 0x00300000;
    CHECK(XeLoadSection(g(&section)) == STATUS_SUCCESS);
    CHECK(section.SectionReferenceCount == 1);
    CHECK(XeLoadSection(g(&section)) == STATUS_SUCCESS);
    CHECK(section.SectionReferenceCount == 2);
    CHECK(section.VirtualAddress == 0x00300000);   // the caller reads the load address from here
}

TEST_CASE("XeUnloadSection drops one reference; unloading a section that is not loaded is an error") {
    KernelFixture f;
    XBE_SECTION_HEADER section{};
    REQUIRE(XeLoadSection(g(&section)) == STATUS_SUCCESS);
    REQUIRE(XeLoadSection(g(&section)) == STATUS_SUCCESS);
    CHECK(XeUnloadSection(g(&section)) == STATUS_SUCCESS);
    CHECK(section.SectionReferenceCount == 1);
    CHECK(XeUnloadSection(g(&section)) == STATUS_SUCCESS);
    CHECK(section.SectionReferenceCount == 0);
    CHECK(XeUnloadSection(g(&section)) == STATUS_INVALID_PARAMETER);
    CHECK(section.SectionReferenceCount == 0);
}

TEST_CASE("XeLoadSection and XeUnloadSection reject a null section") {
    KernelFixture f;
    CHECK(XeLoadSection(nullptr) == STATUS_INVALID_PARAMETER);
    CHECK(XeUnloadSection(nullptr) == STATUS_INVALID_PARAMETER);
}
