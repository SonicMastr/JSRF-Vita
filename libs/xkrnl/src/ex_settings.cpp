// ExQueryNonVolatileSetting (spec M2 §4.6): the console's EEPROM settings, answered from fixed values for a retail
// NTSC-U console set to English, 480p-capable, no widescreen, no parental control. Indexes and values are the XDK's
// XC_VALUE_INDEX and XC_* constants.
#include <cstring>

#include "ex_settings.h"
#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

constexpr ULONG kRegDword = 4;   // REG_DWORD: every setting here is one 32-bit value

struct Setting {
    ULONG index;
    ULONG value;
};

constexpr Setting kSettings[] = {
    {0x000, 0},            // XC_TIMEZONE_BIAS: UTC
    {0x007, 1},            // XC_LANGUAGE: XC_LANGUAGE_ENGLISH
    {0x008, 0x00080000},   // XC_VIDEO_FLAGS: XC_VIDEO_FLAGS_HDTV_480p (no widescreen, no 720p/1080i)
    {0x009, 0},            // XC_AUDIO_FLAGS: stereo
    {0x00A, 0},            // XC_PARENTAL_CONTROL_GAMES: no limit (XapiInitProcess asks for this one, 0x001473BC)
    {0x00C, 0},            // XC_PARENTAL_CONTROL_MOVIES: no limit
    {0x011, 0},            // XC_MISC_FLAGS: none (automatic power-down off, daylight saving off)
    {0x012, 1},            // XC_DVD_REGION: region 1
    {0x103, 0x00400100},   // XC_FACTORY_AV_REGION: NTSC-M
    {0x104, 1},            // XC_FACTORY_GAME_REGION: XC_GAME_REGION_NA
};

}  // namespace

namespace detail {

bool query_setting(ULONG index, ULONG& value) {
    for (const Setting& s : kSettings) {
        if (s.index == index) {
            value = s.value;
            return true;
        }
    }
    return false;
}

}  // namespace detail

NTSTATUS XBOXAPI ExQueryNonVolatileSetting(ULONG ValueIndex, xmem::GuestPtr<ULONG> Type, PVOID Value, ULONG ValueLength,
                                           xmem::GuestPtr<ULONG> ResultLength) {
    const Setting* found = nullptr;
    for (const Setting& s : kSettings) {
        if (s.index == ValueIndex) found = &s;
    }
    if (!found) {
        detail::warn_once("ExQueryNonVolatileSetting", ValueIndex,
                          "unknown setting; returning STATUS_OBJECT_NAME_NOT_FOUND");
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (Type) *Type = kRegDword;
    if (ResultLength) *ResultLength = sizeof(ULONG);   // XAPI's caller at 0x001473BC passes NULL here
    if (ValueLength < sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
    std::memcpy(xmem::host<void>(Value), &found->value, sizeof(ULONG));
    return STATUS_SUCCESS;
}

}  // namespace xkrnl
