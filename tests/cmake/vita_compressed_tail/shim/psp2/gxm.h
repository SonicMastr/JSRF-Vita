#pragma once
// Verified VitaSDK gxm.h ABI values used by the narrow compatibility wrapper.
#include <cstdint>
enum SceGxmTransferColorKeyMode { SCE_GXM_TRANSFER_COLORKEY_NONE = 0 };
enum SceGxmTransferFormat { SCE_GXM_TRANSFER_FORMAT_RAW64 = 0x00120000u,
                          SCE_GXM_TRANSFER_FORMAT_RAW128 = 0x00130000u };
enum SceGxmTransferType { SCE_GXM_TRANSFER_LINEAR = 0, SCE_GXM_TRANSFER_SWIZZLED = 0x00800000u };
struct SceGxmSyncObject;
struct SceGxmNotification;
int sceGxmTransferFinish();
extern "C" int __wrap_sceGxmTransferCopy(uint32_t, uint32_t, uint32_t, uint32_t, SceGxmTransferColorKeyMode,
    SceGxmTransferFormat, SceGxmTransferType, const void*, uint32_t, uint32_t, int32_t,
    SceGxmTransferFormat, SceGxmTransferType, void*, uint32_t, uint32_t, int32_t,
    SceGxmSyncObject*, uint32_t, const SceGxmNotification*);
