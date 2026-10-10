#include <vitaGL.h>
#include <psp2/gxm.h>
#include "gles2/vita_compressed_upload.h"

namespace {
int g_upload_status = 0; // GL and this state belong to the render/context thread.
}
namespace rhi::gles2 { int compressed_upload_status() { return g_upload_status; } }

#if JSRF_VITAGL_POOL_VERIFIED
extern "C" void __real_glCompressedTexImage2D(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);

extern "C" void __wrap_glCompressedTexImage2D(GLenum target, GLint level, GLenum format, GLsizei width,
    GLsizei height, GLint border, GLsizei size, const void* bytes) {
    if (g_upload_status) return; // Do not change any allocation after a failed wait.
    // gpu_utils.o's higher mip levels call vgl_realloc before a new 2D copy.
    // Completing earlier copies protects that allocation; completing this copy
    // also keeps its temporary source alive (M15 Vita driver notes).
    g_upload_status = rhi::gles2::upload_compressed_synchronously(sceGxmTransferFinish, [&] {
        __real_glCompressedTexImage2D(target, level, format, width, height, border, size, bytes);
    });
    // Backend::execute returns this through its normal error path, so the
    // native host persists the diagnostic and exits via M15-D9's end_process.
}
#endif
