// AvSendTVEncoderOption (spec M2 §4.6): commands for the console's TV encoder. D3D sends them while it sets up the
// display. Only the capabilities query is supported; the host has no TV encoder, so every other option is reported as
// unsupported (M2-D7). The function is declared in functions.h; its answer is described in the spec's section 4.6
// "TV encoder" entry.
#include <cstring>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

constexpr ULONG kQueryAvCapabilities = 6;   // AV_QUERY_AV_CAPABILITIES (Ghidra: 0x001935D0 pushes 6)

// ExQueryNonVolatileSetting indexes (src/ex_settings.cpp).
constexpr ULONG kSettingVideoFlags = 0x008;        // XC_VIDEO_FLAGS
constexpr ULONG kSettingFactoryAvRegion = 0x103;   // XC_FACTORY_AV_REGION
constexpr ULONG kDefaultAvRegion = 0x00400100;     // NTSC-M (0x100) at 60 Hz (0x400000), the table's value

// The SMC's AV-pack code (HalBootSMCVideoMode) mapped to the AV_PACK_* value D3D works with.
// What default.xbe shows (Ghidra): D3D's display-mode table (0x0019A728, 12-byte rows whose first word is
// "flags | standard | pack") has a 640x480 480p row, with the 480p flag 0x80000, whose pack byte is 4 (row 4, word
// 0x00480104). XGetVideoFlags (0x0014732C) keeps the HDTV video-flag bits only for SMC codes 1, 5 and 7 or more and
// clears them for 0, 2, 3, 4 and 6; XGetAudioFlags (0x00147378) forces its result to 1 for code 3 and clears the upper
// word of the audio flags for code 6. So the XBE supports only "SMC 1 is the HDTV pack and maps to AV_PACK 4".
// The other names (0 SCART, 2 VGA, 3 RFU, 4 S-Video, 6 standard) and AV_PACK values (3, 5, 2, 6, 1) are the XDK's,
// from documentation, not from the XBE.
ULONG av_pack_for_smc_video_mode(ULONG smc_video_mode) {
    switch (smc_video_mode) {
        case 0: return 3;   // SCART
        case 1: return 4;   // HDTV (component)
        case 2: return 5;   // VGA
        case 3: return 2;   // RFU
        case 4: return 6;   // S-Video
        case 6: return 1;   // standard (composite)
        default: return 0;  // none / unknown
    }
}

// AV_QUERY_AV_CAPABILITIES: the low byte is the AV pack, the next byte the video standard (0x100 NTSC-M), and the
// upper bits are the refresh-rate flag (0x400000 = 60 Hz) and the user's video flags (0x80000 = 480p allowed). The
// standard and refresh bits come from the factory AV region, the flags from XC_VIDEO_FLAGS; both are the values
// ExQueryNonVolatileSetting reports. For this console the result is 0x00480104, the first word of the 640x480 480p
// HDTV row in D3D's mode table.
//
// A real kernel may also mask the two settings (region to its standard and refresh bits, flags to the upper 16 bits).
// That cannot be checked here (the kernel is not part of default.xbe, so Ghidra has nothing to show), and the fixed
// settings table makes no difference, so the values are used as they are.
ULONG av_capabilities() {
    ULONG smc_video_mode = 0;
    if (const void* smc = detail::state().data.get(detail::data_ordinal::HalBootSMCVideoMode)) {
        std::memcpy(&smc_video_mode, smc, sizeof smc_video_mode);
    }
    // If a setting cannot be read (never with the fixed table), answer like an NTSC-M, 60 Hz console with no user
    // flags rather than leaving garbage.
    ULONG type = 0, length = 0;
    ULONG region = kDefaultAvRegion, video_flags = 0;
    if (ExQueryNonVolatileSetting(kSettingFactoryAvRegion, &type, &region, sizeof region, &length) != STATUS_SUCCESS)
        region = kDefaultAvRegion;
    if (ExQueryNonVolatileSetting(kSettingVideoFlags, &type, &video_flags, sizeof video_flags, &length) !=
        STATUS_SUCCESS)
        video_flags = 0;
    return av_pack_for_smc_video_mode(smc_video_mode) | region | video_flags;
}

}  // namespace

NTSTATUS XBOXAPI AvSendTVEncoderOption(PVOID RegisterBase, ULONG Option, ULONG Param, ULONG* Result) {
    (void)RegisterBase;   // the encoder's register window; there is no encoder to talk to
    (void)Param;
    if (Option != kQueryAvCapabilities) {
        detail::warn_once("AvSendTVEncoderOption", Option,
                          "unsupported TV encoder option; returning STATUS_NOT_IMPLEMENTED");
        // Callers may read Result whatever the status is: FUN_00198670 passes an uninitialised local for option 0xF
        // and uses it afterwards (0x0019870F, 0x00198717). Zero is the quietest answer.
        if (Result) *Result = 0;
        return STATUS_NOT_IMPLEMENTED;
    }
    if (!Result) return STATUS_INVALID_PARAMETER;
    *Result = av_capabilities();
    return STATUS_SUCCESS;
}

}  // namespace xkrnl
