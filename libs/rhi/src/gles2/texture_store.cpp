#include "gles2/texture_store.h"

#include <algorithm>
#include <cstdio>

#include "gles2/gl_formats.h"

namespace rhi::gles2 {
namespace {

std::string status_text(gl::GLenum status) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%04X", unsigned(status));
    return text;
}

}  // namespace

bool TextureStore::enable_direct_uploads(const DirectUploadOptions& options, std::string& err) {
    if (direct_uploads_ || !textures_.empty() || !options.completion || options.read_framebuffer == 0 ||
        options.source_limit == 0) {
        err = "direct compressed uploads need a completion and a read framebuffer, before any texture exists";
        return false;
    }
    direct_uploads_ = std::make_unique<VitaCompressedUploader>(gl_, options);
    return true;
}

bool TextureStore::retire_direct_uploads(std::string& err) {
    return !direct_uploads_ || direct_uploads_->retire(err);
}

TextureStore::~TextureStore() {
    for (const auto& entry : textures_) {
        const Entry& e = entry.second;
        if (e.framebuffer) gl_.DeleteFramebuffers(1, &e.framebuffer);
        if (e.texture) gl_.DeleteTextures(1, &e.texture);
        if (e.renderbuffer) gl_.DeleteRenderbuffers(1, &e.renderbuffer);
    }
    for (const Scratch& s : scratch_depths_) gl_.DeleteRenderbuffers(1, &s.renderbuffer);
    if (white_) gl_.DeleteTextures(1, &white_);
}

bool TextureStore::initialize(std::string& err) {
    // The texel a stage without a texture reads: opaque white (spec M5 §2.2), sampled from every unit that has no
    // texture, with point filtering and no mipmaps so it is complete.
    const uint8_t white_texel[4] = {255, 255, 255, 255};
    gl_.GenTextures(1, &white_);
    gl_.ActiveTexture(gl::TEXTURE0);
    gl_.BindTexture(gl::TEXTURE_2D, white_);
    gl_.TexImage2D(gl::TEXTURE_2D, 0, gl::GLint(gl::RGBA), 1, 1, 0, gl::RGBA, gl::UNSIGNED_BYTE, white_texel);
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::GLint(gl::NEAREST));
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::GLint(gl::NEAREST));
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::GLint(gl::CLAMP_TO_EDGE));
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::GLint(gl::CLAMP_TO_EDGE));
    if (gl_.GetError() != 0) {
        err = "cannot create the white texture";
        return false;
    }
    return true;
}

bool TextureStore::create(const TextureCreate& create, std::string& err) {
    Entry entry;
    entry.desc = create.desc;
    const TextureDesc& d = create.desc;
    if (direct_uploads_ && !check_direct_upload_texture(d, err)) {
        err = "texture " + std::to_string(create.id) + ": " + err;
        return false;
    }
    switch (d.usage) {
        case TextureUsage::Sampled:
            // Its levels are defined by the uploads (upload()).
            gl_.GenTextures(1, &entry.texture);
            break;
        case TextureUsage::ColorTarget:
            gl_.GenTextures(1, &entry.texture);
            gl_.ActiveTexture(gl::TEXTURE0);
            gl_.BindTexture(gl::TEXTURE_2D, entry.texture);
            gl_.TexImage2D(gl::TEXTURE_2D, 0, gl::GLint(gl::RGBA), gl::GLsizei(d.width), gl::GLsizei(d.height), 0,
                           gl::RGBA, gl::UNSIGNED_BYTE, nullptr);
            gl_.GenFramebuffers(1, &entry.framebuffer);
            gl_.BindFramebuffer(gl::FRAMEBUFFER, entry.framebuffer);
            gl_.FramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, entry.texture, 0);
            break;
        case TextureUsage::DepthTarget:
            gl_.GenRenderbuffers(1, &entry.renderbuffer);
            gl_.BindRenderbuffer(gl::RENDERBUFFER, entry.renderbuffer);
            gl_.RenderbufferStorage(gl::RENDERBUFFER, gl::DEPTH24_STENCIL8_OES, gl::GLsizei(d.width),
                                    gl::GLsizei(d.height));
            break;
    }
    if (gl_.GetError() != 0) {
        err = "cannot create GL objects for texture " + std::to_string(create.id);
        return false;
    }
    textures_[create.id] = entry;
    return true;
}

bool TextureStore::upload(const TextureUpdate& update, const std::vector<uint8_t>& arena, std::string& err) {
    if (!upload_error_.empty()) {
        err = upload_error_;
        return false;
    }
    Entry& entry = textures_.at(update.id);
    const TextureDesc& d = entry.desc;
    const gl::GLsizei width = gl::GLsizei(std::max<uint32_t>(1, d.width >> update.mip));
    const gl::GLsizei height = gl::GLsizei(std::max<uint32_t>(1, d.height >> update.mip));
    const uint8_t* bytes = update.pixels ? update.pixels->data() + update.data.offset : arena.data() + update.data.offset;
    gl_.ActiveTexture(gl::TEXTURE0);
    gl_.BindTexture(gl::TEXTURE_2D, entry.texture);
    const gl::GLenum compressed = gl_compressed_format(d.format);
    if (direct_uploads_ && compressed != 0) {
        std::string reason;
        if (!direct_uploads_->upload(d, update.mip, bytes, update.data.size, reason)) {
            upload_error_ = "texture " + std::to_string(update.id) + " mip " + std::to_string(update.mip) + ": " +
                            reason;
            err = upload_error_;
            return false;
        }
        // Only a level the driver accepted counts towards the texture's alpha (opaque_alpha.h).
        entry.alpha.update(d, update.mip, bytes, update.data.size);
        return true;
    }
    entry.alpha.update(d,update.mip,bytes,update.data.size);
    if (compressed != 0) {
        gl_.CompressedTexImage2D(gl::TEXTURE_2D, gl::GLint(update.mip), compressed, width, height, 0,
                                 gl::GLsizei(update.data.size), bytes);
    } else {
        gl_.TexImage2D(gl::TEXTURE_2D, gl::GLint(update.mip), gl::GLint(gl::RGBA), width, height, 0, gl::RGBA,
                       gl::UNSIGNED_BYTE, bytes);
    }
    return true;
}

void TextureStore::destroy(TextureId id) {
    const auto it = textures_.find(id);
    if (it == textures_.end()) return;
    const Entry& e = it->second;
    if (e.framebuffer) gl_.DeleteFramebuffers(1, &e.framebuffer);
    if (e.texture) gl_.DeleteTextures(1, &e.texture);
    if (e.renderbuffer) {
        // A color target's framebuffer may still have this renderbuffer attached; forget it so the next pass attaches
        // its own depth again.
        for (auto& other : textures_)
            if (other.second.attached_depth == e.renderbuffer) other.second.attached_depth = 0;
        gl_.DeleteRenderbuffers(1, &e.renderbuffer);
    }
    textures_.erase(it);
}

bool TextureStore::opaque_alpha(TextureId id) const {
    if (!id) return true; // initialize() creates an opaque white fallback.
    const auto found = textures_.find(id);
    return found != textures_.end() && found->second.alpha.all_opaque(found->second.desc);
}

int TextureStore::whole_chain(TextureId id) const {
    const auto found = textures_.find(id);
    if (found == textures_.end()) return -1;
    return whole_mip_chain(found->second.desc) ? 1 : 0;
}

void TextureStore::bind(int unit, TextureId id, const Sampler& sampler) {
    gl_.ActiveTexture(gl::TEXTURE0 + gl::GLenum(unit));
    if (id == 0) {
        gl_.BindTexture(gl::TEXTURE_2D, white_);
        return;
    }
    Entry& entry = textures_.at(id);
    gl_.BindTexture(gl::TEXTURE_2D, entry.texture);
    apply_sampler(entry, sampler);
}

void TextureStore::apply_sampler(Entry& entry, const Sampler& sampler) {
    if (entry.sampler_set && entry.sampler == sampler) return;
    const bool whole_chain = whole_mip_chain(entry.desc);
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::GLint(gl_min_filter(sampler, whole_chain)));
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::GLint(gl_mag_filter(sampler)));
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::GLint(gl_wrap(sampler.u)));
    gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::GLint(gl_wrap(sampler.v)));
    entry.sampler = sampler;
    entry.sampler_set = true;
}

gl::GLuint TextureStore::depth_renderbuffer(uint32_t width, uint32_t height) {
    for (const Scratch& s : scratch_depths_)
        if (s.width == width && s.height == height) return s.renderbuffer;
    gl::GLuint renderbuffer = 0;
    gl_.GenRenderbuffers(1, &renderbuffer);
    gl_.BindRenderbuffer(gl::RENDERBUFFER, renderbuffer);
    gl_.RenderbufferStorage(gl::RENDERBUFFER, gl::DEPTH24_STENCIL8_OES, gl::GLsizei(width), gl::GLsizei(height));
    scratch_depths_.push_back(Scratch{width, height, renderbuffer, false});
    return renderbuffer;
}

bool TextureStore::bind_target(const Target& target, bool*& color_written, bool*& depth_written, std::string& err) {
    Entry& color = textures_.at(target.color);   // the texture table has checked both ids (texture_table.h)
    gl::GLuint depth = 0;
    if (target.depth != 0) {
        Entry& d = textures_.at(target.depth);
        depth = d.renderbuffer;
        depth_written = &d.written;
    } else {
        depth = depth_renderbuffer(color.desc.width, color.desc.height);
        for (Scratch& s : scratch_depths_)
            if (s.renderbuffer == depth) depth_written = &s.written;
    }
    color_written = &color.written;
    gl_.BindFramebuffer(gl::FRAMEBUFFER, color.framebuffer);
    if (color.attached_depth != depth) {
        // GLES2 has no combined depth-stencil attachment point: the packed renderbuffer goes to both.
        gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER, gl::DEPTH_ATTACHMENT, gl::RENDERBUFFER, depth);
        gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER, gl::STENCIL_ATTACHMENT, gl::RENDERBUFFER, depth);
        color.attached_depth = depth;
        // vitaGL's glFramebufferRenderbuffer (framebuffers.o) purges the framebuffer's depth and stencil on every
        // attach (gl_driver.h): what the depth buffer held is gone, so the pass must clear it as if it were new.
        if (!keeps_depth_across_attach_) *depth_written = false;
    }
    const gl::GLenum status = gl_.CheckFramebufferStatus(gl::FRAMEBUFFER);
    if (status != gl::FRAMEBUFFER_COMPLETE) {
        err = "the framebuffer of texture " + std::to_string(target.color) + " is incomplete (" + status_text(status) +
              ")";
        return false;
    }
    return true;
}

bool TextureStore::bind_for_readback(TextureId id, uint32_t& width, uint32_t& height) {
    const auto found = textures_.find(id);
    if (found == textures_.end() || found->second.desc.usage != TextureUsage::ColorTarget) return false;
    gl_.BindFramebuffer(gl::FRAMEBUFFER, found->second.framebuffer);
    width = found->second.desc.width;
    height = found->second.desc.height;
    return true;
}

}  // namespace rhi::gles2
