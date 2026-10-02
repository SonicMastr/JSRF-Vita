#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include "kernel_fixture.h"

using namespace xkrnl;

// AvSendTVEncoderOption (ordinal 2): Ghidra shows D3D calling it as (RegisterBase, Option, Param, Result*), four
// stdcall arguments; CMiniport_GetDisplayCapabilities (0x001935C0) passes (NULL, 6, 0, &cache).

TEST_CASE("AvSendTVEncoderOption(AV_QUERY_AV_CAPABILITIES) reports an NTSC-M console with an HDTV pack and 480p") {
    KernelFixture f;
    ULONG capabilities = 0;
    CHECK(AvSendTVEncoderOption(nullptr, 6, 0, &capabilities) == STATUS_SUCCESS);
    // Pack 4 (AV_PACK_HDTV) | video standard 0x100 (NTSC-M) | 0x400000 (60 Hz) | 0x80000 (480p allowed). This is
    // exactly the first word of the 640x480 480p row of D3D's display-mode table (default.xbe 0x0019A728 + 4 * 12).
    CHECK(capabilities == 0x00480104);
}

TEST_CASE("AvSendTVEncoderOption(AV_QUERY_AV_CAPABILITIES) needs a Result pointer") {
    KernelFixture f;
    CHECK(AvSendTVEncoderOption(nullptr, 6, 0, nullptr) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("AvSendTVEncoderOption leaves other options unsupported and warns once per option (M2-D7)") {
    KernelFixture f(HostHooks{nullptr, &capture_log});
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    ULONG result = 0x1234;
    CHECK(AvSendTVEncoderOption(nullptr, 11 /* AV_OPTION_FLICKER_FILTER */, 3, &result) == STATUS_NOT_IMPLEMENTED);
    CHECK(AvSendTVEncoderOption(nullptr, 11, 0, &result) == STATUS_NOT_IMPLEMENTED);
    CHECK(result == 0x1234);   // untouched
    CHECK(count_log_lines_starting_with("AvSendTVEncoderOption") == 1);
}
