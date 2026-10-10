#include <vitaGL.h>
#include <psp2/gxm.h>
#include "gles2/vita_compressed_upload.h"

#if JSRF_VITAGL_POOL_VERIFIED
extern "C" void __real_glCompressedTexImage2D(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);

extern "C" void __wrap_glCompressedTexImage2D(GLenum target, GLint level, GLenum format, GLsizei width,
    GLsizei height, GLint border, GLsizei size, const void* bytes) {
    if (rhi::gles2::compressed_upload_status()) return; // Do not change allocations after a failed wait.
    // gpu_utils.o's higher mip levels call vgl_realloc before a new 2D copy.
    // Completing earlier copies protects that allocation; completing this copy
    // also keeps its temporary source alive (M15 Vita driver notes).
    const int status = rhi::gles2::upload_compressed_synchronously(sceGxmTransferFinish, [&] {
        __real_glCompressedTexImage2D(target, level, format, width, height, border, size, bytes);
    });
    rhi::gles2::record_compressed_upload_error(status);
    // Backend::execute returns this through its normal error path, so the
    // native host persists the diagnostic and exits via M15-D9's end_process.
}
#endif
