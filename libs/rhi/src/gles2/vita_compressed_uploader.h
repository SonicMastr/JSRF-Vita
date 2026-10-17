#pragma once
// Direct compressed uploads (M16): the owner of a compressed level's source bytes while vitaGL's GPU still reads them.
//
// A vitaGL archive built with TEXTURE_UPLOADS_SPEEDHACK=1 (scripts/build_vitagl.sh) skips the copy the driver otherwise
// makes of a compressed level: for a level whose sides are powers of two, at most 2048 pixels high (and, for BC2, at
// most 2048 wide), glCompressedTexImage2D queues a GPU transfer that reads the caller's bytes after the call returns
// (ed51b21 source/utils/gpu_utils.c, gpu_alloc_compressed_texture: the "default" branch for DXT1, UBC2 for DXT3).
// Frame and arena bytes are reused as soon as the backend returns, so each such level is uploaded from a copy in
// GPU-readable memory that this uploader owns, and freed only after the driver's transfers are known to be done:
//
//   barrier (GL error check, glFinish, GL error check, UploadCompletion::wait, GL error check)
//   copy the level into a 16-byte aligned source of at most kDirectUploadSourceLimit bytes, zero padded
//   glCompressedTexImage2D from that source; GL error check
//   barrier without glFinish (the upload submitted no draw), then free the source
//
// The barrier before the call lets no draw that samples the texture, and no earlier transfer, still run when the
// driver reallocates the texture's storage for a new level. A level the driver swizzles on the CPU during the call
// (not a power of two, or too large) is passed the caller's bytes and gets the same two barriers.
//
// When a step after the copy fails, the source stays allocated ("quarantined"): the GPU may still read it, and
// nothing proves otherwise until a later barrier succeeds. retire() frees it after such a barrier; the uploader's
// destructor never frees it. Every failure is reported, never retried.
//
// Textures the transfer cannot take are refused when they are created (check_direct_upload_texture): a mip level
// under 4 pixels on a side would be a transfer of zero blocks along that axis (w / 4 in gpu_utils.c), and the driver
// keeps such tails in RGBA storage that this uploader does not manage.
#include <cstddef>
#include <cstdint>
#include <string>

#include "gles2/gl_api.h"
#include "gles2/gl_context.h"
#include "rhi/rhi.h"

namespace rhi::gles2 {

struct DirectUploadOptions {
    const UploadCompletion* completion = nullptr;   // the context's (gl_context.h); must outlive the uploader
    gl::GLuint read_framebuffer = 0;                // the framebuffer completion waits read a pixel of: the back buffer
    size_t source_limit = kDirectUploadSourceLimit;
};

// Whether direct uploads can define every level of a texture. Formats other than BC1 and BC2 need nothing and pass.
// False with `err` set for a compressed texture that is not Sampled, has a zero side or one over 4096, has 0 or more
// than 13 mip levels, has more levels than its sides allow, or whose last level is under 4 pixels on a side.
bool check_direct_upload_texture(const TextureDesc& desc, std::string& err);

class VitaCompressedUploader {
public:
    VitaCompressedUploader(const gl::Functions& gl, const DirectUploadOptions& options) : gl_(gl), options_(options) {}
    VitaCompressedUploader(const VitaCompressedUploader&) = delete;
    VitaCompressedUploader& operator=(const VitaCompressedUploader&) = delete;

    // Defines level `mip` of the texture bound to GL_TEXTURE_2D from the whole level's `size` bytes at `bytes`.
    // False with `err` set on any failure (a quarantined source from an earlier failure included).
    bool upload(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size, std::string& err);
    // Frees a quarantined source once a barrier succeeds. True when there is none, or it was freed.
    bool retire(std::string& err);
    size_t quarantined_bytes() const { return quarantined_size_; }

private:
    bool check_gl_error(std::string& err);
    bool barrier(bool finish_draws, std::string& err);
    void free_quarantined();

    const gl::Functions& gl_;
    DirectUploadOptions options_;
    void* quarantined_ = nullptr;
    size_t quarantined_size_ = 0;
};

}  // namespace rhi::gles2
