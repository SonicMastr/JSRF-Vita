#include "gles2/vita_compressed_uploader.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "gles2/gl_formats.h"

namespace rhi::gles2 {
namespace {

bool compressed(TextureFormat format) { return format == TextureFormat::BC1 || format == TextureFormat::BC2; }

// The levels a texture of this size can have: one per halving of its longer side, down to 1.
uint32_t natural_levels(const TextureDesc& desc) {
    uint32_t levels = 1;
    for (uint32_t side = std::max(desc.width, desc.height); side > 1; side /= 2) ++levels;
    return levels;
}

bool power_of_two(uint32_t value) { return value != 0 && (value & (value - 1)) == 0; }

}  // namespace

bool check_direct_upload_texture(const TextureDesc& desc, std::string& err) {
    if (!compressed(desc.format)) return true;
    if (desc.usage != TextureUsage::Sampled || desc.width == 0 || desc.height == 0 || desc.width > 4096 ||
        desc.height > 4096 || desc.mip_levels == 0 || desc.mip_levels > 13) {
        err = "compressed texture description outside direct uploads' bounds";
        return false;
    }
    if (desc.mip_levels > natural_levels(desc)) {
        err = "compressed texture has more mip levels than its size allows";
        return false;
    }
    const uint32_t last = desc.mip_levels - 1;
    if (std::max(1u, desc.width >> last) < 4 || std::max(1u, desc.height >> last) < 4) {
        err = "compressed mip levels under 4 pixels are not supported by direct uploads";
        return false;
    }
    return true;
}

bool VitaCompressedUploader::check_gl_error(std::string& err) {
    const gl::GLenum error = gl_.GetError();
    if (error == 0) return true;
    char text[48];
    std::snprintf(text, sizeof text, "compressed upload GL error 0x%04X", unsigned(error));
    if (err.empty()) err = text;
    return false;
}

bool VitaCompressedUploader::barrier(bool finish_draws, std::string& err) {
    if (!check_gl_error(err)) return false;
    // glFinish waits for queued draws, which may sample the texture whose storage the next level reallocates. It does
    // not wait for the driver's transfer queue; the completion's readback does (vita_upload_completion.h).
    if (finish_draws) {
        gl_.Finish();
        if (!check_gl_error(err)) return false;
    }
    if (!options_.completion->wait(options_.read_framebuffer, err)) return false;
    return check_gl_error(err);
}

void VitaCompressedUploader::free_quarantined() {
    options_.completion->free_source(quarantined_);
    quarantined_ = nullptr;
    quarantined_size_ = 0;
}

bool VitaCompressedUploader::retire(std::string& err) {
    if (!quarantined_) return true;
    if (!barrier(true, err)) return false;
    free_quarantined();
    return true;
}

bool VitaCompressedUploader::upload(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size,
                                    std::string& err) {
    if (quarantined_) {
        err = "an earlier compressed upload's source still awaits completion";
        return false;
    }
    if (!compressed(desc.format) || mip >= desc.mip_levels || !bytes || size != texture_level_size(desc, mip)) {
        err = "invalid whole-level compressed upload";
        return false;
    }
    const uint32_t width = std::max(1u, desc.width >> mip);
    const uint32_t height = std::max(1u, desc.height >> mip);
    // The levels the driver copies with a GPU transfer that reads `data` after the call (the header's citation).
    const bool transfer = power_of_two(width) && power_of_two(height) && height <= 2048 &&
                          (desc.format == TextureFormat::BC1 || width <= 2048);
    size_t source_size = 0;
    if (transfer) {
        if (width < 4 || height < 4) {
            err = "direct compressed uploads exclude levels under 4 pixels";
            return false;
        }
        // The transfer reads height / 4 rows of width / 4 blocks, linear, with a stride of one row: exactly the level.
        const size_t block_bytes = desc.format == TextureFormat::BC1 ? 8 : 16;
        const size_t span = size_t(height / 4) * size_t(width / 4) * block_bytes;
        // Rounded up to the 16-byte granule vglMemalign hands out; the padding is zeroed and never read.
        source_size = (span + 15) & ~size_t(15);
        if (span != size || source_size > options_.source_limit) {
            err = "compressed level exceeds the direct upload source limit";
            return false;
        }
    }
    if (!barrier(true, err)) return false;
    const void* source = bytes;
    if (transfer) {
        void* owned = options_.completion->allocate_source(source_size);
        if (!owned) {
            err = "cannot allocate a GPU-readable compressed upload source";
            return false;
        }
        if (reinterpret_cast<uintptr_t>(owned) % 16 != 0) {
            options_.completion->free_source(owned);
            err = "the compressed upload source is not 16-byte aligned";
            return false;
        }
        std::memset(owned, 0, source_size);
        std::memcpy(owned, bytes, size);
        // From here until a barrier succeeds the GPU may read it.
        quarantined_ = owned;
        quarantined_size_ = source_size;
        source = owned;
    }
    gl_.CompressedTexImage2D(gl::TEXTURE_2D, gl::GLint(mip), gl_compressed_format(desc.format), gl::GLsizei(width),
                             gl::GLsizei(height), 0, gl::GLsizei(size), source);
    if (!check_gl_error(err)) return false;
    // The upload submitted no draw, so only the transfers need waiting for: before the source is freed, and before a
    // later level's reallocation can move the storage this transfer writes.
    if (!barrier(false, err)) return false;
    if (quarantined_) free_quarantined();
    return true;
}

}  // namespace rhi::gles2
