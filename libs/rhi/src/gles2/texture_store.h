#pragma once
// The GL objects behind rhi texture ids, and the framebuffers passes draw into (spec M3b §4.3, M8-D3; spec M13 §3).
// The backend has already checked every command against its TextureTable (texture_table.h), so the store does not
// check again.
//   - A sampled texture is a GL texture. Its levels are defined as the frame uploads them: RGBA8 with glTexImage2D,
//     BC1 and BC2 with glCompressedTexImage2D as S3TC (EXT_texture_compression_s3tc).
//   - A color target is an RGBA8 GL texture with one level and its own framebuffer object.
//   - A depth target is never sampled (texture_table.h refuses it), so it is a D24S8 renderbuffer
//     (OES_packed_depth_stencil): GLES2 has no depth textures without another extension.
// GLES2 keeps sampling state in the texture, not in a sampler object, so the store sets a texture's parameters when a
// draw binds it with a sampler other than the last one. A texture two stages of one draw bind with different samplers
// therefore samples with the later stage's in both; the SDL GPU backend has a sampler per stage.
// With direct uploads enabled (enable_direct_uploads; vita_compressed_uploader.h), BC1 and BC2 levels go through the
// uploader, which owns their source bytes until vitaGL's transfers finish; otherwise the frame's bytes go straight to
// glCompressedTexImage2D, which has finished with them when it returns.
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "gles2/gl_api.h"
#include "opaque_alpha.h"
#include "gles2/vita_compressed_uploader.h"
#include "rhi/rhi.h"

namespace rhi::gles2 {

class TextureStore {
public:
    // `keeps_depth_across_attach`: DriverTraits' (gl_driver.h); false on vitaGL.
    TextureStore(const gl::Functions& gl, bool keeps_depth_across_attach)
        : gl_(gl), keeps_depth_across_attach_(keeps_depth_across_attach) {}
    ~TextureStore();
    TextureStore(const TextureStore&) = delete;
    TextureStore& operator=(const TextureStore&) = delete;

    // Sends every later BC1 and BC2 level through a direct uploader (vita_compressed_uploader.h). Only before the first
    // texture is created, once, and with a completion and a read framebuffer; false with `err` set otherwise.
    bool enable_direct_uploads(const DirectUploadOptions& options, std::string& err);
    // Frees a source a failed direct upload kept, after a barrier shows the driver is done with it. Call it while the
    // completion's read framebuffer still exists (the backend's destructor does, after glFinish).
    bool retire_direct_uploads(std::string& err);

    // False with `err` set when the texture cannot be created; with direct uploads, a compressed texture they cannot
    // define (check_direct_upload_texture) is refused before any GL object exists.
    bool create(const TextureCreate& create, std::string& err);
    // Defines one level from the frame's arena bytes (or the update's own pixels). The texture is bound to texture
    // unit 0 afterwards. The first failure is kept: it and every later call return false with
    // "texture <id> mip <n>: <reason>", and no later call touches GL.
    bool upload(const TextureUpdate& update, const std::vector<uint8_t>& arena, std::string& err);
    void destroy(TextureId id);
    // Binds texture `id` (0: the 1x1 opaque white texture) to texture unit `unit` with `sampler`'s parameters.
    void bind(int unit, TextureId id, const Sampler& sampler);
    bool opaque_alpha(TextureId id) const;
    // Whether texture `id` holds a whole mip chain down to 1x1 (whole_mip_chain, gl_formats.h), which decides whether
    // its GL min filter samples mipmaps: 1 yes, 0 no, -1 for an id the store does not hold (direct_reads.h).
    int whole_chain(TextureId id) const;

    // Binds the framebuffer of a pass on a target texture (spec M8-D3), and says through the flags whether each
    // attachment has been written before (pass_clear.h). A target without a depth texture draws with a scratch depth
    // renderbuffer of its size, so every pass has a depth buffer. On a driver that loses a depth buffer's contents when
    // a framebuffer attaches it (vitaGL), a depth buffer the target's framebuffer attaches anew counts as unwritten, so
    // the pass clears it. False with `err` set when GL calls the framebuffer incomplete.
    bool bind_target(const Target& target, bool*& color_written, bool*& depth_written, std::string& err);
    // Binds the framebuffer of color target `id` for reading its pixels (M17-D18, Backend::read_color_image) and
    // gives its size. False for an id that is not a live color target. Draws no pass and changes no written flag.
    bool bind_for_readback(TextureId id, uint32_t& width, uint32_t& height);

    // Creates the white texture. False with `err` set on failure.
    bool initialize(std::string& err);

private:
    struct Entry {
        TextureDesc desc;
        rhi::detail::TextureAlphaLevels alpha;
        gl::GLuint texture = 0;        // sampled textures and color targets
        gl::GLuint renderbuffer = 0;   // depth targets
        gl::GLuint framebuffer = 0;    // color targets
        gl::GLuint attached_depth = 0;   // the renderbuffer the framebuffer has now (color targets)
        bool written = false;          // a target: drawn into (or cleared) at least once
        bool sampler_set = false;      // `sampler` is what the texture's parameters hold
        Sampler sampler;
    };
    struct Scratch {
        uint32_t width, height;
        gl::GLuint renderbuffer;
        bool written;
    };
    gl::GLuint depth_renderbuffer(uint32_t width, uint32_t height);
    void apply_sampler(Entry& entry, const Sampler& sampler);

    const gl::Functions& gl_;
    bool keeps_depth_across_attach_;
    std::unique_ptr<VitaCompressedUploader> direct_uploads_;   // null: the stock path
    std::string upload_error_;                                 // the first failed upload's message, kept
    std::unordered_map<TextureId, Entry> textures_;
    std::vector<Scratch> scratch_depths_;   // one per target size that drew without a depth target
    gl::GLuint white_ = 0;
};

}  // namespace rhi::gles2
