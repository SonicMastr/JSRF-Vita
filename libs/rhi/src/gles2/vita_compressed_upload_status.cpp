#include "gles2/vita_compressed_upload.h"

namespace {
int g_upload_status = 0; // GL and both wrappers belong to the render/context thread.
} // namespace

namespace rhi::gles2 {
int compressed_upload_status() { return g_upload_status; }

void record_compressed_upload_error(int status) {
    // A nested mip-tail wait can fail before the outer uploader's final drain
    // succeeds. Preserve that first error (M15 Vita driver notes).
    if (!g_upload_status && status) g_upload_status = status;
}
} // namespace rhi::gles2
