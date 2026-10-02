#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>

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

TEST_CASE("AvSendTVEncoderOption maps each SMC video mode to its AV_PACK value") {
    // What default.xbe supports (Ghidra): only SMC 1 = HDTV = AV_PACK 4. D3D's 640x480 480p row (0x0019A758, word
    // 0x00480104) carries pack 4, and XGetVideoFlags (0x0014732C) keeps the HDTV bits only for SMC 1, 5 and 7 or more
    // while clearing them for 0, 2, 3, 4 and 6. XGetAudioFlags (0x00147378) treats 3 (forces 1) and 6 (clears the
    // upper word) specially. The remaining names and values (0 SCART -> 3, 2 VGA -> 5, 3 RFU -> 2, 4 S-Video -> 6,
    // 6 standard -> 1, anything else -> 0) are the XDK's, from documentation, not from the XBE; this test pins them
    // so a change is deliberate.
    struct Case {
        ULONG smc_video_mode;
        ULONG expected_pack;
    };
    const Case cases[] = {{0, 3}, {1, 4}, {2, 5}, {3, 2}, {4, 6}, {5, 0}, {6, 1}, {7, 0}};
    for (const Case& c : cases) {
        KernelFixture f;
        std::memcpy(f.kernel->data_export(356 /* HalBootSMCVideoMode */), &c.smc_video_mode, sizeof c.smc_video_mode);
        ULONG capabilities = 0xFFFFFFFF;
        REQUIRE(AvSendTVEncoderOption(nullptr, 6, 0, &capabilities) == STATUS_SUCCESS);
        INFO("SMC video mode ", c.smc_video_mode);
        CHECK((capabilities & 0xFF) == c.expected_pack);
        CHECK((capabilities & ~ULONG(0xFF)) == 0x00480100);   // standard, 60 Hz and 480p do not depend on the pack
    }
}

TEST_CASE("AvSendTVEncoderOption leaves other options unsupported, warns once per option and zeroes Result (M2-D7)") {
    KernelFixture f(HostHooks{nullptr, &capture_log});
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    // FUN_00198670 (0x00198670) passes an uninitialised stack local as Result for option 0xF and reads it back
    // (0x0019870F, 0x00198717), so an unsupported option must not leave Result untouched.
    ULONG result = 0x1234;
    CHECK(AvSendTVEncoderOption(nullptr, 11 /* AV_OPTION_FLICKER_FILTER */, 3, &result) == STATUS_NOT_IMPLEMENTED);
    CHECK(result == 0);
    result = 0x1234;
    CHECK(AvSendTVEncoderOption(nullptr, 11, 0, &result) == STATUS_NOT_IMPLEMENTED);
    CHECK(count_log_lines_starting_with("AvSendTVEncoderOption") == 1);   // the same option again: no second warning
    result = 0x1234;
    CHECK(AvSendTVEncoderOption(nullptr, 15 /* AV_OPTION_GUESS_FIELD */, 0, &result) == STATUS_NOT_IMPLEMENTED);
    CHECK(result == 0);
    CHECK(count_log_lines_starting_with("AvSendTVEncoderOption") == 2);   // another option: one more warning
    CHECK(AvSendTVEncoderOption(nullptr, 9 /* AV_OPTION_BLANK_SCREEN */, 1, nullptr) == STATUS_NOT_IMPLEMENTED);
}
