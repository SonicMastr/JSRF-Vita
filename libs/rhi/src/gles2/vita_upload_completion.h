#pragma once
// The Vita's upload completion (gl_context.h, UploadCompletion) for direct compressed uploads
// (vita_compressed_uploader.h), through vitaGL's public API only:
//   - wait(): vglReadPixels of one pixel of the given framebuffer. vitaGL's readback ends in sceGxmTransferFinish,
//     which returns once every queued transfer, the upload copies included, has completed (ed51b21
//     source/framebuffers.c:140, in _glReadPixels_gpu, which vglReadPixels calls at 765-768). Only the read
//     binding changes, and it is restored, so no draw state moves. The void API reports no wait result; the uploader
//     checks glGetError around it.
//   - allocate_source(): vglMemalign from vitaGL's memory pools, which the GPU can read (vitaGL.h), freed with vglFree.
// The pixel the readback writes is one such allocation, made by initialize() and freed with the object.
#include <string>

#include "gles2/gl_context.h"

namespace rhi::gles2 {

class VitaUploadCompletion final : public UploadCompletion {
public:
    VitaUploadCompletion() = default;
    VitaUploadCompletion(const VitaUploadCompletion&) = delete;
    VitaUploadCompletion& operator=(const VitaUploadCompletion&) = delete;
    ~VitaUploadCompletion() override;

    // Allocates the readback pixel; vitaGL must be initialized. False with `err` set when it cannot.
    bool initialize(std::string& err);
    bool wait(uint32_t read_framebuffer, std::string& err) const override;
    void* allocate_source(size_t bytes) const override;
    void free_source(void* source) const override;

private:
    void* pixel_ = nullptr;
};

}  // namespace rhi::gles2
