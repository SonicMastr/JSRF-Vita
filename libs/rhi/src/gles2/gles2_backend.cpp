// rhi on OpenGL ES 2.0 (spec M13 §3, M15): the SDL GPU backend's work (sdlgpu/sdlgpu_backend.cpp) on any GLES2-class
// GPU, a desktop's through SDL3 or the Vita's through vitaGL (gl_context.h). Each frame:
//   1. the frame is validated, and its texture commands checked against the textures earlier frames left
//      (texture_table.h); the textures it creates are created and the levels it updates are uploaded;
//   2. vertices and indices go to one frame buffer on the desktop (arena_runs.h), or to draw-relative buffers on
//      vitaGL, whose vertex patcher otherwise retains a program per changing VBO offset (M15 Vita notes);
//   3. the passes run on the offscreen 640x480 back buffer or on target textures (spec M8-D3), a Clear inside a pass
//      clearing in place, and each draw setting its own program, state, textures, attributes and uniforms;
//   4. at a probe frame the back buffer is read back (spec M3b §4.7);
//   5. the back buffer is drawn to the display, 4:3 and centred, and the context swaps;
//   6. the textures the frame destroys are deleted.
//
// Orientation. D3D puts a target's top row first in memory and GL its bottom row. The vertex program negates y
// (shaders/fixed.vert.glsl, to_gl_clip_space), so D3D pixel row r lands in GL window row r, which is memory row r: every
// target is stored top row first, as D3D stores it and as the game's textures are uploaded. Hence a texture coordinate
// v means the same row in an uploaded texture and in a target, D3D's top-left viewport goes to glViewport unchanged
// (window y = D3D y), the winding rule turns round (gl_formats.h, gl_front_face), the probe reads rows top first, and
// only the final present flips (shaders/present.vert.glsl).
#include <xplat/xplat.h>
#include <xplat/profile.h>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <cstring>
#include <memory>
#include <vector>
#include <utility>

#include "arena_runs.h"
#include "gles2/gl_api.h"
#include "gles2/gl_context.h"
#include "gles2/gl_driver.h"
#include "gles2/gl_formats.h"
#include "gles2/draw_buffers.h"
#include "gles2/program_inputs.h"
#include "gles2/programs.h"
#include "gles2/pipeline_cache.h"
#include <rhi/vertex_payload.h>
#include "gles2/texture_store.h"
#include "opaque_alpha.h"
#include "pass_clear.h"
#include "probe_report.h"
#include "program_uniforms.h"
#include "rhi/rhi.h"
#include "texture_table.h"

namespace rhi {
namespace {

using namespace rhi::gles2;

// Razor scopes preserve the original call order,
// arguments and result. Inclusive wall intervals include preemption/driver waits.
template<class F>
decltype(auto) profile_step(const char* label, F&& action) {
    const xplat::ProfileScope scope(label);
    return std::forward<F>(action)();
}

constexpr uint32_t kBackBufferWidth = 640;   // the Xbox frame (plan ruling R2)
constexpr uint32_t kBackBufferHeight = 480;

// The default of each attribute a layout lacks, in AttribSlot order (D3D's defaults for a missing attribute, as the
// SDL GPU backend's defaults buffer holds them): position (0,0,0,1), normal 0, diffuse opaque white, specular 0,
// UV0-UV3 (0,0,0,1).
const float kDefaultAttributes[kAttributeCount][4] = {
    {0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 1}, {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1},
};

// Two bounded triangles: vitaGL's viewport does not clip an oversized present
// triangle to the 4:3 rectangle (device screenshot, Vita notes section 5).
const float kPresentCorners[12] = {-1, -1, -1, 1, 1, -1, 1, -1, -1, 1, 1, 1};

std::string hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%04X", unsigned(value));
    return text;
}

gl::GLboolean gl_bool(bool value) {
    return value ? gl::GLboolean(1) : gl::GLboolean(0);
}

// The offscreen back buffer: an RGBA8 texture and a D24S8 renderbuffer in one framebuffer.
struct BackBuffer {
    gl::GLuint texture = 0;
    gl::GLuint depth = 0;
    gl::GLuint framebuffer = 0;
    bool written = false;   // both attachments share one flag (pass_clear.h)
};

class Gles2Backend : public Backend {
public:
    Gles2Backend(std::unique_ptr<GlContext> context, const GpuOptions& options)
        : context_(std::move(context)),
          traits_(context_->traits()),
          textures_(gl_, traits_.keeps_depth_across_attach),
          programs_(gl_, context_.get(), options.gles2_nondependent_reads.value_or(kNondependentReadsDefault)),
          pending_probes_(options.probe_frames),
          probe_dir_(options.probe_dir), log_(options.log), gpu_vertices_(options.experimental_gpu_vertices) {
        std::sort(pending_probes_.begin(), pending_probes_.end());
        if (!options.shader_identity_dir.empty()) programs_.log_identities_to(options.shader_identity_dir, options.log);
    }

    ~Gles2Backend() override {
        // Complete commands before releasing any buffers/textures as well
        // as the retained program variants (M16-D2). Never wait per draw.
        if (gl_.Finish) gl_.Finish();
        // A direct upload's source kept after a failure is freed only once the driver is done with it, which needs the
        // back buffer for the completion's readback (vita_compressed_uploader.h); a failure leaves it allocated.
        std::string retire_error;
        if (!textures_.retire_direct_uploads(retire_error) && log_) log_("GLES2 texture uploads: " + retire_error);
        report_statistics();
        if (back_.framebuffer) gl_.DeleteFramebuffers(1, &back_.framebuffer);
        if (back_.texture) gl_.DeleteTextures(1, &back_.texture);
        if (back_.depth) gl_.DeleteRenderbuffers(1, &back_.depth);
        if (arena_buffer_) gl_.DeleteBuffers(1, &arena_buffer_);
        if (draw_index_buffer_) gl_.DeleteBuffers(1, &draw_index_buffer_);
        if (present_buffer_) gl_.DeleteBuffers(1, &present_buffer_);
    }

    bool initialize(std::string& err) {
        invalidate_draw_state();
        const auto lookup = [](void* user, const char* name) {
            return static_cast<GlContext*>(user)->proc_address(name);
        };
        if (!gl::load_functions(gl_, lookup, context_.get(), err)) return false;
        drain_errors();   // whatever the context's creation left
        const char* extensions = reinterpret_cast<const char*>(gl_.GetString(gl::EXTENSIONS));
        gl::GLint max_fragment_vectors = 0;
        gl_.GetIntegerv(gl::MAX_FRAGMENT_UNIFORM_VECTORS, &max_fragment_vectors);
        drain_errors();
        err = check_driver(traits_, extensions, max_fragment_vectors);
        if (!err.empty()) return false;
        // The pixel-store alignments stay at their default of 4 bytes, which every transfer here meets: an RGBA8 row
        // is 4 bytes a texel, compressed uploads ignore the unpack alignment, and the probe reads 640-texel RGBA rows.
        // (vitaGL's glPixelStorei, textures.o, accepts only GL_UNPACK_ROW_LENGTH and fails the alignments.)
        // Dithering is on by default in GL; D3D and the SDL GPU backend write exact bytes. vitaGL never dithers and
        // refuses the cap (gl_driver.h).
        if (traits_.accepts_dither) gl_.Disable(gl::DITHER);
        drain_errors();
        if (!programs_.create(err) || !textures_.initialize(err) || !create_back_buffer(err)) return false;
        // Direct compressed uploads (vita_compressed_uploader.h) wait for the driver through a readback of the back
        // buffer, so they start once it exists and before the first texture.
        if (const UploadCompletion* completion = context_->upload_completion()) {
            DirectUploadOptions direct;
            direct.completion = completion;
            direct.read_framebuffer = back_.framebuffer;
            if (!textures_.enable_direct_uploads(direct, err)) return false;
        }
        gl_.GenBuffers(1, &arena_buffer_);
        if (traits_.patches_vertex_offsets) gl_.GenBuffers(1, &draw_index_buffer_);
        gl_.GenBuffers(1, &present_buffer_);
        gl_.BindBuffer(gl::ARRAY_BUFFER, present_buffer_);
        gl_.BufferData(gl::ARRAY_BUFFER, sizeof kPresentCorners, kPresentCorners, gl::STATIC_DRAW);
        return check_error("starting the GLES2 backend", err);
    }

    const char* name() const override { return context_->name(); }
    bool supports_nv2a_vertices() const override { return gpu_vertices_; }
    void report_statistics() override {
        if (final_statistics_reported_) return;
        final_statistics_reported_ = true;
        report_vertex_counts();
    }

    // M17-D18: the back buffer's or a color target's pixels, top row first (the orientation note above), as the frames
    // so far left them. A target's framebuffer may have a depth buffer attached that the read does not need; the read
    // binds only the framebuffer and the next pass binds its own.
    bool read_color_image(TextureId target, ColorImage& image, std::string& err) override {
        invalidate_draw_state();
        uint32_t width = kBackBufferWidth, height = kBackBufferHeight;
        if (target == 0) {
            gl_.BindFramebuffer(gl::FRAMEBUFFER, back_.framebuffer);
        } else if (!textures_.bind_for_readback(target, width, height)) {
            err = "texture " + std::to_string(target) + " is not a live colour target";
            return false;
        }
        std::vector<uint8_t> pixels(size_t(width) * height * 4);
        gl_.ReadPixels(0, 0, gl::GLsizei(width), gl::GLsizei(height), gl::RGBA, gl::UNSIGNED_BYTE, pixels.data());
        if (!check_error("reading back colour", err)) return false;
        image.width = width;
        image.height = height;
        image.rgba = std::move(pixels);
        return true;
    }

    bool execute(const FrameList& frame, std::string& err) override {
        invalidate_draw_state();
        const xplat::ProfileScope profile("GLES2 frame execute");
        err = profile_step("GLES2 frame validation", [&] { return validate(frame); });
        if (err.empty()) err = refuse_resident_vertices(frame, "the GLES2 backend");
        if (!err.empty()) return false;
        // Fixed point packets carry an explicit float PSIZE. Validate before
        // changing resources; NV2A fallback validates its generated packet.
        for (const auto& draw : frame.draws()) {
            if (draw.program.vertex == VertexMode::Nv2a) continue;
            for (uint8_t i = 0; i < draw.layout.count; ++i) {
                const auto& attribute = draw.layout.attributes[i];
                if (attribute.slot != AttribSlot::PointSize) continue;
                if (attribute.type != AttribType::Float1 || draw.prim != Prim::PointList) {
                    err = "point size requires a float point-list attribute"; return false;
                }
                for (size_t vertex = 0; vertex < draw.vertices.size / draw.layout.stride; ++vertex) {
                    uint32_t bits;
                    std::memcpy(&bits, frame.bytes(draw.vertices) +
                        vertex * draw.layout.stride + attribute.offset, sizeof bits);
                    const uint32_t magnitude = bits & 0x7FFFFFFFu;
                    if (magnitude >= 0x7F800000u || ((bits >> 31) && magnitude)) {
                        err = "point size must be finite and nonnegative"; return false;
                    }
                }
            }
        }
        err = profile_step("GLES2 texture commands", [&] { return detail::apply_texture_commands(frame, table_); });
        if (!err.empty()) return false;
        for (const TextureCreate& create : frame.texture_creates()) {
            if (!profile_step("GLES2 texture creation", [&] { return textures_.create(create, err); })) return false;
        }
        for (const TextureUpdate& update : frame.texture_updates()) {
            if (!profile_step("GLES2 texture upload", [&] { return textures_.upload(update, frame.arena(), err); }))
                return false;
        }
        profile_step("GLES2 frame vertex upload", [&] { upload_vertices(frame); });
        if (!profile_step("GLES2 passes", [&] { return run_passes(frame, err); })) {
            invalidate_draw_state();
            return false;
        }
        if (frame.frame_number() % 600 == 0) report_vertex_counts();
        if (programs_.admission_error()) {
            invalidate_draw_state();
            err = "GL error " + hex(programs_.admission_error()) + " at combiner admission";
            return false;
        }
        if (detail::take_due_probes(pending_probes_, frame.frame_number())) probe(frame);
        profile_step("GLES2 present", [&] { present(); });
        for (const TextureId id : frame.texture_destroys()) textures_.destroy(id);
        return check_error("frame " + std::to_string(frame.frame_number()), err);
    }

private:
    // The owner/context stays current on the render thread. Pass helpers,
    // diagnostic readback and presentation can write state outside a draw.
    void invalidate_draw_state() {
        programs_.invalidate_program_binding();
        pipeline_cache_.invalidate();
    }

    // Clears GL's error flags. Called after the calls a driver may refuse without harm, so that such a refusal is not
    // reported by the next step's check (vitaGL's glGetError returns its one stored error and clears it, so a stale
    // error would fail whatever checks next). A desktop driver keeps one flag per kind of error, hence the loop; it is
    // bounded because a lost context may report an error on every call.
    void drain_errors() {
        for (int i = 0; i < 16; ++i) {
            if (gl_.GetError() == 0) return;
        }
    }

    bool check_error(const std::string& when, std::string& err) {
        const gl::GLenum error = gl_.GetError();
        if (error == 0) return true;
        invalidate_draw_state();
        err = "GL error " + hex(error) + " while " + when;
        return false;
    }

    bool create_back_buffer(std::string& err) {
        gl_.GenTextures(1, &back_.texture);
        gl_.ActiveTexture(gl::TEXTURE0);
        gl_.BindTexture(gl::TEXTURE_2D, back_.texture);
        gl_.TexImage2D(gl::TEXTURE_2D, 0, gl::GLint(gl::RGBA), kBackBufferWidth, kBackBufferHeight, 0, gl::RGBA,
                       gl::UNSIGNED_BYTE, nullptr);
        // Sampled only by the present program, which scales it: linear, clamped, no mipmaps.
        gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::GLint(gl::LINEAR));
        gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::GLint(gl::LINEAR));
        gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::GLint(gl::CLAMP_TO_EDGE));
        gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::GLint(gl::CLAMP_TO_EDGE));
        gl_.GenRenderbuffers(1, &back_.depth);
        gl_.BindRenderbuffer(gl::RENDERBUFFER, back_.depth);
        gl_.RenderbufferStorage(gl::RENDERBUFFER, gl::DEPTH24_STENCIL8_OES, kBackBufferWidth, kBackBufferHeight);
        gl_.GenFramebuffers(1, &back_.framebuffer);
        gl_.BindFramebuffer(gl::FRAMEBUFFER, back_.framebuffer);
        gl_.FramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, back_.texture, 0);
        gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER, gl::DEPTH_ATTACHMENT, gl::RENDERBUFFER, back_.depth);
        gl_.FramebufferRenderbuffer(gl::FRAMEBUFFER, gl::STENCIL_ATTACHMENT, gl::RENDERBUFFER, back_.depth);
        const gl::GLenum status = gl_.CheckFramebufferStatus(gl::FRAMEBUFFER);
        if (status != gl::FRAMEBUFFER_COMPLETE) {
            err = "the 640x480 back buffer's framebuffer is incomplete (" + hex(status) + ")";
            return false;
        }
        return true;
    }

    // The arena's vertex and index runs, each at its arena offset in one buffer, which is both the vertex buffer and
    // the index buffer of every draw (GLES2 lets one buffer serve both targets). glBufferData first gives the frame
    // fresh storage, so the driver need not wait for the previous frame's draws.
    void upload_vertices(const FrameList& frame) {
        if (traits_.patches_vertex_offsets) return; // Draw-relative uploads keep Vita shader layouts stable.
        const std::vector<ArenaRange> runs = detail::vertex_index_runs(frame);
        if (runs.empty()) return;
        gl_.BindBuffer(gl::ARRAY_BUFFER, arena_buffer_);
        gl_.BufferData(gl::ARRAY_BUFFER, gl::GLsizeiptr(frame.arena().size()), nullptr, gl::STREAM_DRAW);
        for (const ArenaRange& run : runs) {
            gl_.BufferSubData(gl::ARRAY_BUFFER, gl::GLintptr(run.offset), gl::GLsizeiptr(run.size),
                              frame.arena().data() + run.offset);
        }
    }

    // Runs the frame's passes, clears and draws in command order.
    bool run_passes(const FrameList& frame, std::string& err) {
        size_t passes = 0, clears = 0, draws = 0;
        for (const Command c : frame.commands()) {
            switch (c) {
                case Command::BeginPass:
                    if (!begin_pass(frame.pass_target(passes), frame.pass_clear(passes), err)) return false;
                    ++passes;
                    break;
                case Command::Clear:
                    // GL clears inside a pass in place; what the pass has never written was cleared when it began.
                    clear(frame.clears()[clears++]);
                    break;
                case Command::Draw:
                    if (!draw(frame, frame.draws()[draws++], err)) return false;
                    break;
                default:
                    break;   // BeginFrame, EndPass, Present and the texture commands have no work here
            }
        }
        return true;
    }

    bool begin_pass(const Target& target, const ClearOp& clear_op, std::string& err) {
        invalidate_draw_state();
        bool* color_written = &back_.written;
        bool* depth_written = &back_.written;
        if (target.color != 0) {
            if (!textures_.bind_target(target, color_written, depth_written, err)) return false;
        } else {
            gl_.BindFramebuffer(gl::FRAMEBUFFER, back_.framebuffer);
        }
        clear(detail::first_use_clear(clear_op, *color_written, *depth_written));
        return true;
    }

    // Clears what `op` names on the bound framebuffer. glClear obeys the write masks and the scissor test, so every
    // mask is opened first; the next draw sets its own.
    void clear(const ClearOp& op) {
        invalidate_draw_state();
        gl::GLbitfield mask = 0;
        if (op.color) {
            gl_.ColorMask(1, 1, 1, 1);
            gl_.ClearColor(op.rgba[0], op.rgba[1], op.rgba[2], op.rgba[3]);
            mask |= gl::COLOR_BUFFER_BIT;
        }
        if (op.depth) {
            gl_.DepthMask(1);
            gl_.ClearDepthf(op.z);
            mask |= gl::DEPTH_BUFFER_BIT;
        }
        if (op.stencil) {
            gl_.StencilMask(0xFF);
            gl_.ClearStencil(op.s);
            mask |= gl::STENCIL_BUFFER_BIT;
        }
        gl_.Disable(gl::SCISSOR_TEST);
        if (mask != 0) gl_.Clear(mask);
    }

    bool draw(const FrameList& frame, const DrawCall& source, std::string& err) {
        const gl::GLuint vertex_buffer = arena_buffer_, index_buffer = draw_index_buffer_;
        const NativeVertexProgram* native_program = nullptr;
        // Which stages may sample without their LOD bias (M16-D2b), from the filters their textures will carry. The
        // bits are part of the program key; with non-dependent reads off they stay 0 and the programs are unchanged.
        const uint8_t lod_free = programs_.nondependent_reads() ?
            lod_free_stages(source, [&](TextureId id) { return textures_.whole_chain(id); }) : uint8_t(0);
        if (source.program.vertex == VertexMode::Nv2a) {
            // GPU-only design (2026-10-14): numeric behavior belongs to the
            // shader. Frame validation already checked owned ranges/layouts;
            // no interval scan or CPU execution precedes the GPU lookup.
            if (!gpu_vertices_) {
                err = "NV2A draw requires GPU vertex execution";
                return false;
            }
            std::string reason;
            native_program = profile_step("GLES2 native program lookup", [&] { return programs_.vertex(source, reason, lod_free, frame.arena().data()); });
            if (!native_program) {
                err = "GLES2 GPU vertex program unavailable: " + reason;
                return false;
            }
            if (++gpu_vertex_draws_ == 1 && log_) log_("GLES2 NV2A GPU draw admitted");
            if (!bounded_fallback_logged_ && programs_.bounded_fallbacks() && log_) {
                bounded_fallback_logged_ = true;
                log_("GLES2 bounded vertex fallback to the strict pair: " + programs_.bounded_fallback_reason());
            }
        }
        const DrawCall& d = source;
        bool point_attribute = false;
        for (uint8_t i = 0; i < d.layout.count && !native_program; ++i)
            point_attribute |= d.layout.attributes[i].slot == AttribSlot::PointSize;
        const FixedProgram* point_program = point_attribute ? programs_.points(d.program.combiners, err) : nullptr;
        if (point_attribute && !point_program) return false;
        std::string fallback;
        const bool opaque = !native_program && !point_program && detail::opaque_stage_material(d) &&
            textures_.opaque_alpha(d.textures[0].texture) && textures_.opaque_alpha(d.textures[1].texture) &&
            profile_step("GLES2 opaque vertex scan", [&] { return detail::opaque_stage_vertices(frame.arena(),d); });
        // M17-D20: the decision is counted here, before any program is chosen, so the count is the same whichever
        // program (or fallback) the draw then gets, and equals the gxm renderer's over the same draws.
        opaque_certificate_.note(opaque);
        const FixedProgram& program = native_program ? native_program->pixel :
            point_program ? *point_program : (d.program.combiners ? programs_.combiner(d, fallback, lod_free) :
                programs_.stages(d,opaque ? CompareFunc::Always : d.program.alpha_test,fallback,lod_free));
        count_generic_fragment(d, program, native_program);
        if (!fallback.empty()) {
            ++combiner_fallbacks_;
            bool reported = false;
            for (size_t i = 0; i < fallback_reason_count_; ++i) reported |= fallback_reasons_[i] == fallback;
            // Eight remembered admissions plus the stage policy and two
            // saturation reasons bound
            // diagnostic storage. Count every fallback and report each cause.
            if (!reported && fallback_reason_count_ < fallback_reasons_.size()) {
                fallback_reasons_[fallback_reason_count_++] = fallback;
                if (log_) log_(std::string(d.program.combiners ? "GLES2 combiner fallback: " : "GLES2 stage fallback: ") +
                    fallback + " (total " + std::to_string(combiner_fallbacks_) + ")");
            }
        }
        profile_step("GLES2 fixed uniforms", [&] {
            programs_.use_program(program.id);
            set_uniforms(program, d);
        });
        if (native_program) {
            const xplat::ProfileScope native_uniforms("GLES2 native uniforms");
            if (!native_program->arithmetic_initialized) {
                // One immutable special value per linked program, not a
                // per-draw classification, proof, or constant sanitization.
                const float special[4] = {std::numeric_limits<float>::quiet_NaN(),
                    std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),
                    std::numeric_limits<float>::max()};
                if (native_program->arithmetic_special != -1)
                    gl_.Uniform4fv(native_program->arithmetic_special,1,special);
                native_program->arithmetic_initialized = true;
            }
            const auto& data = *d.vertex_data;
            const float target[4] = {data.width(), data.height(), data.depth_scale(), 0};
            gl_.Uniform4fv(native_program->target, 1, target);
            for (size_t pair = 0; pair < 2; ++pair)
                if (native_program->texture_scale[pair] != -1)
                    gl_.Uniform4fv(native_program->texture_scale[pair],1,d.vertex_texture_scale[pair*2]);
            if (native_program->relative_constants != -1)
                gl_.Uniform4fv(native_program->relative_constants,192,data.constants().front().data());
            for (size_t i = 0; i < native_program->constants.size(); ++i)
                if (native_program->constants[i] != -1)
                    gl_.Uniform4fv(native_program->constants[i], 1, data.constants()[i].data());
        }
        profile_step("GLES2 texture bindings", [&] {
            for (int stage = 0; stage < 4; ++stage)
                textures_.bind(stage, d.textures[stage].texture, d.textures[stage].sampler);
        });
        const auto binding = profile_step("GLES2 draw buffer uploads", [&] { return bind_draw_buffers(gl_, traits_, frame, d, vertex_buffer, index_buffer); });
        profile_step("GLES2 vertex attributes", [&] { set_attributes(d, binding.vertex_offset, vertex_buffer); });
        if (point_attribute) {
            for (uint8_t i = 0; i < d.layout.count; ++i) {
                const auto& attribute = d.layout.attributes[i];
                if (attribute.slot != AttribSlot::PointSize) continue;
                gl_.EnableVertexAttribArray(kAttributeCount);
                gl_.VertexAttribPointer(kAttributeCount, 1, gl::FLOAT, 0, gl::GLsizei(d.layout.stride),
                    reinterpret_cast<const void*>(uintptr_t(binding.vertex_offset) + attribute.offset));
            }
        }
        profile_step("GLES2 pipeline state", [&] { set_pipeline(d.pipeline); });
        const Viewport viewport = native_program ?
            Viewport{0,0,d.vertex_data->width(),d.vertex_data->height(),0,1} : d.viewport;
        gl_.Viewport(gl::GLint(viewport.x), gl::GLint(viewport.y), gl::GLsizei(viewport.width),
                     gl::GLsizei(viewport.height));
        gl_.DepthRangef(viewport.min_z, viewport.max_z);
        const gl::GLenum mode = gl_primitive(d.prim);
        if (d.indices.size != 0) {
            // Indices are 16-bit (validate()); binding supplies the frame or draw-relative range base.
            const uintptr_t offset = uintptr_t(binding.index_offset) + uintptr_t(d.first) * 2;
            profile_step("GLES2 draw submission", [&] { gl_.DrawElements(mode, gl::GLsizei(d.count), gl::UNSIGNED_SHORT, reinterpret_cast<const void*>(offset)); });
        } else {
            profile_step("GLES2 draw submission", [&] { gl_.DrawArrays(mode, gl::GLint(d.first), gl::GLsizei(d.count)); });
        }
        // Retire the extra fixed point attribute from current GL state. Raw
        // NV2A and ordinary entries retain their original eight-slot layout.
        if (point_attribute) gl_.DisableVertexAttribArray(kAttributeCount);
        return true;
    }

    // One attribute per AttribSlot location: from the arena buffer at the draw's vertices when the layout has it,
    // otherwise the constant default.
    void set_attributes(const DrawCall& d, uint32_t vertex_offset, gl::GLuint buffer) {
        gl_.BindBuffer(gl::ARRAY_BUFFER, buffer);
        for (gl::GLuint location = 0; location < kAttributeCount; ++location) {
            const VertexAttribute* from = nullptr;
            for (uint8_t i = 0; i < d.layout.count && i < 8; ++i)
                if (uint32_t(d.layout.attributes[i].slot) == location) from = &d.layout.attributes[i];
            if (!from) {
                gl_.DisableVertexAttribArray(location);
                gl_.VertexAttrib4fv(location, kDefaultAttributes[location]);
                continue;
            }
            const AttributeFormat format = gl_attribute(from->type);
            const uintptr_t offset = uintptr_t(vertex_offset) + from->offset;
            gl_.EnableVertexAttribArray(location);
            gl_.VertexAttribPointer(location, format.components, format.type, gl_bool(format.normalized),
                                    gl::GLsizei(d.layout.stride), reinterpret_cast<const void*>(offset));
        }
    }

    void set_pipeline(const PipelineState& p) {
        pipeline_cache_.apply(gl_, context_.get(), p, [&] { set_pipeline_uncached(p); });
    }

    void set_pipeline_uncached(const PipelineState& p) {
        if (p.blend_enable) {
            gl_.Enable(gl::BLEND);
            gl_.BlendFunc(gl_blend_factor(p.src), gl_blend_factor(p.dst));
            gl_.BlendEquation(gl_blend_op(p.blend_op));
        } else {
            gl_.Disable(gl::BLEND);
        }
        gl_.ColorMask(gl_bool(p.color_write_mask & 1), gl_bool(p.color_write_mask & 2), gl_bool(p.color_write_mask & 4),
                      gl_bool(p.color_write_mask & 8));
        // GL neither tests nor writes depth with the test off, which is D3D's rule too.
        if (p.depth_enable) {
            gl_.Enable(gl::DEPTH_TEST);
            gl_.DepthFunc(gl_compare(p.depth_func));
            gl_.DepthMask(gl_bool(p.depth_write));
        } else {
            gl_.Disable(gl::DEPTH_TEST);
        }
        // D3D8 has one-sided stencil: one state for both faces, which is what the GLES2 calls without "Separate" set.
        if (p.stencil.enable) {
            gl_.Enable(gl::STENCIL_TEST);
            gl_.StencilFunc(gl_compare(p.stencil.func), p.stencil.ref, p.stencil.read_mask);
            gl_.StencilOp(gl_stencil_op(p.stencil.fail), gl_stencil_op(p.stencil.depth_fail),
                          gl_stencil_op(p.stencil.pass));
            gl_.StencilMask(p.stencil.write_mask);
        } else {
            gl_.Disable(gl::STENCIL_TEST);
        }
        if (p.cull == CullMode::None) {
            gl_.Disable(gl::CULL_FACE);
        } else {
            gl_.Enable(gl::CULL_FACE);
            gl_.CullFace(gl_cull_face(p.cull));
            gl_.FrontFace(gl_front_face(p.front_face));
        }
    }

    void report_vertex_counts() const {
        if (log_ && opaque_certificate_.certified())
            log_("GLES2 opaque certificate: " + std::to_string(opaque_certificate_.certified()) + " draws");
        // A short trial may stop before the next 600-frame report, or the
        // queue may drop that frame. Render-loop exit reports every admission
        // even when the native host bypasses backend destruction.
        if (log_ && gpu_vertex_draws_)
            log_("GLES2 vertices: GPU draws " + std::to_string(gpu_vertex_draws_) +
                 ", CPU fallbacks 0");
        if (log_ && generic_draws_)
            log_("GLES2 generic fragment draws: " + std::to_string(generic_draws_) + " of " +
                 std::to_string(fragment_draws_) + " (NV2A pairs " + std::to_string(generic_pair_draws_) + "), " +
                 std::to_string(generic_vertices_) + " vertices");
    }

    bool final_statistics_reported_ = false;

    // The draws whose fragment is a generic interpreter rather than a direct program (FixedProgram::generic): the
    // fixed path's admission fallbacks (logged above), point pairs, and NV2A pairs whose direct source was refused.
    // An NV2A pair names its reason once. The counts show how much of a frame still runs the ~260-cycle interpreter
    // on the Vita (M16-D2b); pixel counts would need GPU counters, so vertices stand in for the draw's size.
    void count_generic_fragment(const DrawCall& d, const FixedProgram& program, const NativeVertexProgram* native) {
        ++fragment_draws_;
        if (!program.generic) return;
        ++generic_draws_;
        generic_vertices_ += d.count;
        if (!native) return;
        ++generic_pair_draws_;
        if (native->generic_reported) return;
        native->generic_reported = true;
        if (log_) log_(std::string(d.program.combiners ? "GLES2 generic combiner fallback: " :
                                                         "GLES2 generic stage fallback: ") + native->generic_fragment);
    }

    void set_uniforms(const FixedProgram& p, const DrawCall& d) {
        upload_draw_uniforms(gl_, p, d);
    }

    // Reads the back buffer, top row first (the orientation note above), and reports it (probe_report.h).
    void probe(const FrameList& frame) {
        invalidate_draw_state();
        std::vector<uint8_t> pixels(size_t(kBackBufferWidth) * kBackBufferHeight * 4);
        gl_.BindFramebuffer(gl::FRAMEBUFFER, back_.framebuffer);
        gl_.ReadPixels(0, 0, kBackBufferWidth, kBackBufferHeight, gl::RGBA, gl::UNSIGNED_BYTE, pixels.data());
        float clear_rgba[4];
        last_color_clear(frame, clear_rgba);
        detail::report_probe(frame.frame_number(), pixels.data(), kBackBufferWidth, kBackBufferHeight, clear_rgba,
                             probe_dir_, log_);
    }

    // Draws the back buffer into the display's largest centred 4:3 rectangle, black around it, and swaps.
    void present() {
        invalidate_draw_state();
        int width = 0, height = 0;
        context_->drawable_size(width, height);
        gl_.BindFramebuffer(gl::FRAMEBUFFER, 0);
        if (width > 0 && height > 0) {
            gl_.Viewport(0, 0, width, height);
            clear(ClearOp{true, {0, 0, 0, 1}, false, 1.0f, false, 0});
            const PresentRect rect = present_rect(width, height);
            gl_.Viewport(rect.x, rect.y, rect.width, rect.height);
            gl_.Disable(gl::BLEND);
            gl_.Disable(gl::DEPTH_TEST);
            gl_.Disable(gl::STENCIL_TEST);
            gl_.Disable(gl::CULL_FACE);
            gl_.ColorMask(1, 1, 1, 1);
            programs_.use_program(programs_.present().id);
            gl_.Uniform1i(programs_.present().back_buffer, 0);
            gl_.ActiveTexture(gl::TEXTURE0);
            gl_.BindTexture(gl::TEXTURE_2D, back_.texture);
            gl_.BindBuffer(gl::ARRAY_BUFFER, present_buffer_);
            for (gl::GLuint location = 1; location < kAttributeCount; ++location) gl_.DisableVertexAttribArray(location);
            gl_.EnableVertexAttribArray(0);   // in_corner is the present program's only attribute, at location 0
            gl_.VertexAttribPointer(0, 2, gl::FLOAT, 0, 0, nullptr);
            gl_.DrawArrays(gl::TRIANGLES, 0, 6);
        }
        context_->swap();
        invalidate_draw_state();
    }

    std::unique_ptr<GlContext> context_;   // first: the GL objects below are deleted while it is still current
    DriverTraits traits_;
    gl::Functions gl_{};
    TextureStore textures_;
    Programs programs_;
    PipelineCache pipeline_cache_;
    uint64_t combiner_fallbacks_ = 0;
    bool bounded_fallback_logged_ = false;   // M16-D3a: the first bounded draw drawn with its strict pair
    std::array<std::string, kMaxCombinerVariants + 3> fallback_reasons_;
    size_t fallback_reason_count_ = 0;
    BackBuffer back_;
    gl::GLuint arena_buffer_ = 0;
    gl::GLuint draw_index_buffer_ = 0;
    gl::GLuint present_buffer_ = 0;
    std::vector<uint64_t> pending_probes_;
    std::string probe_dir_;
    std::function<void(const std::string&)> log_;
    bool gpu_vertices_ = false;
    uint64_t gpu_vertex_draws_ = 0;
    detail::OpaqueCounter opaque_certificate_;
    uint64_t fragment_draws_ = 0, generic_draws_ = 0, generic_pair_draws_ = 0, generic_vertices_ = 0;
    detail::TextureTable table_;
};

}  // namespace

std::unique_ptr<Backend> create_gles2_backend(xplat_window* window, const GpuOptions& options, std::string& err) {
    std::unique_ptr<GlContext> context = create_context(window, options, err);
    if (!context) return nullptr;
    auto backend = std::make_unique<Gles2Backend>(std::move(context), options);
    if (!backend->initialize(err)) return nullptr;
    return backend;
}

}  // namespace rhi
