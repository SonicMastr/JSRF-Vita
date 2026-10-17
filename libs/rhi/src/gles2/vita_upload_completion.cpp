#include <vitaGL.h>

#include "gles2/vita_upload_completion.h"

namespace rhi::gles2 {
namespace {

// Each GL call here is checked at once: vitaGL's glGetError returns its one stored error and clears it (gl_driver.h),
// so a later check would name the wrong call.
bool succeeded(const char* operation, std::string& err) {
    const GLenum error = glGetError();
    if (error == GL_NO_ERROR) return true;
    err = std::string(operation) + ": GL error " + std::to_string(unsigned(error));
    return false;
}

}  // namespace

VitaUploadCompletion::~VitaUploadCompletion() {
    if (pixel_) vglFree(pixel_);
}

bool VitaUploadCompletion::initialize(std::string& err) {
    if (pixel_) return true;
    // One RGBA8 pixel, in a 16-byte granule of GPU-readable pool memory: the readback writes it through the GPU.
    pixel_ = vglMemalign(16, 16);
    if (!pixel_) {
        err = "cannot allocate the upload completion's readback pixel";
        return false;
    }
    return true;
}

bool VitaUploadCompletion::wait(uint32_t read_framebuffer, std::string& err) const {
    if (!pixel_) {
        err = "the upload completion is not initialized";
        return false;
    }
    // GL_READ_FRAMEBUFFER and its binding are OpenGL ES 3.0 names vitaGL accepts (ed51b21 get_info.c:671-673 for the
    // query, framebuffers.c:305-311 for the bind): only the read framebuffer changes, never the draw framebuffer.
    GLint saved = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &saved);
    if (!succeeded("querying the read framebuffer before an upload wait", err)) return false;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(read_framebuffer));
    bool ok = succeeded("binding the upload wait's read framebuffer", err);
    if (ok) {
        vglReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel_);
        ok = succeeded("the upload wait's readback", err);
    }
    // Restored even after a failure, so a failed wait leaves no binding changed; the first error is the one reported.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(saved));
    std::string restore_error;
    const bool restored = succeeded("restoring the read framebuffer after an upload wait", restore_error);
    if (ok && !restored) err = restore_error;
    return ok && restored;
}

void* VitaUploadCompletion::allocate_source(size_t bytes) const {
    if (bytes == 0 || bytes > kDirectUploadSourceLimit || bytes % 16 != 0) return nullptr;
    return vglMemalign(16, uint32_t(bytes));
}

void VitaUploadCompletion::free_source(void* source) const {
    vglFree(source);
}

}  // namespace rhi::gles2
