// Compatibility for the SHA-256-verified vitaGL upload path, not a general
// replacement for GXM transfers (M15 Vita driver notes, gpu_utils.o).
#include <vitaGL.h>
#include <psp2/gxm.h>
#include "gles2/vita_compressed_tail.h"
#include "gles2/vita_compressed_upload.h"

#if JSRF_VITAGL_POOL_VERIFIED
extern "C" int __real_sceGxmTransferCopy(uint32_t, uint32_t, uint32_t, uint32_t, SceGxmTransferColorKeyMode,
    SceGxmTransferFormat, SceGxmTransferType, const void*, uint32_t, uint32_t, int32_t,
    SceGxmTransferFormat, SceGxmTransferType, void*, uint32_t, uint32_t, int32_t,
    SceGxmSyncObject*, uint32_t, const SceGxmNotification*);

extern "C" int __wrap_sceGxmTransferCopy(uint32_t width, uint32_t height, uint32_t key_value, uint32_t key_mask,
    SceGxmTransferColorKeyMode key_mode, SceGxmTransferFormat source_format, SceGxmTransferType source_type,
    const void* source, uint32_t source_x, uint32_t source_y, int32_t source_stride,
    SceGxmTransferFormat destination_format, SceGxmTransferType destination_type, void* destination,
    uint32_t destination_x, uint32_t destination_y, int32_t destination_stride,
    SceGxmSyncObject* sync, uint32_t sync_flags, const SceGxmNotification* notification) {
    const uint32_t block_bytes = source_format == SCE_GXM_TRANSFER_FORMAT_RAW64 ? 8u :
                                 source_format == SCE_GXM_TRANSFER_FORMAT_RAW128 ? 16u : 0u;
    const auto layout = rhi::gles2::compressed_tail_layout(width, height, block_bytes, source_stride);
    if (layout && source && destination && source_format == destination_format &&
        source_type == SCE_GXM_TRANSFER_LINEAR && destination_type == SCE_GXM_TRANSFER_SWIZZLED &&
        !source_x && !source_y && !destination_x && !destination_y && destination_stride >= 0 &&
        !key_value && !key_mask && key_mode == SCE_GXM_TRANSFER_COLORKEY_NONE &&
        !sync && !sync_flags && !notification) {
        // glFinish ends the driver's current scene and waits for 3D readers
        // (gxm.o 0x111C). TransferFinish separately waits for earlier 2D writes
        // (SDK Graphics guide §4). Only then may the CPU write the mip pointer
        // provided by the driver; no texture layout or mip offset is guessed.
        glFinish();
        const int result = sceGxmTransferFinish();
        if (result) {
            rhi::gles2::record_compressed_upload_error(result);
            return result;
        }
        rhi::gles2::copy_compressed_tail(layout, source, destination);
        return 0;
    }
    return __real_sceGxmTransferCopy(width, height, key_value, key_mask, key_mode,
        source_format, source_type, source, source_x, source_y, source_stride,
        destination_format, destination_type, destination, destination_x, destination_y, destination_stride,
        sync, sync_flags, notification);
}
#endif
