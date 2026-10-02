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
    // The SMC codes are the ones XGetVideoFlags (0x0014732C) and XGetAudioFlags (0x00147378) switch on: 0 SCART,
    // 1 HDTV (the only code that keeps the HDTV video-flag bits), 3 RFU (audio forced to mono), 6 standard
    // (composite). That corroborates those four; 2 (VGA) and 4 (S-Video) are the usual SMC codes, and 5 is unused.
    // The AV_PACK values are those D3D's mode table uses: HDTV rows carry 4, VGA rows 5 (default.xbe 0x0019A728).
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
