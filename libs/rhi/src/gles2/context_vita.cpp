// The GLES2 backend's context on the PS Vita (gl_context.h): vitaGL, which implements OpenGL ES 2.0 on sceGxm and
// compiles GLSL at run time by translating it to Cg for vitaShaRK (libshacccg.suprx, which the user installs on the
// device; vitaGL.h). The installed SDL3 has no Vita GL driver (its SDL_vitagl*.c objects are empty), so vitaGL owns the
// display here and the xplat window is only the event pump's (libs/xplat/src/vita/window.cpp).
#include <vitaGL.h>
#include <rhi/rhi.h>
#include <xplat/profile.h>
#include <climits>
#include <cstdio>
#include <utility>

#include "gles2/gl_context.h"
#include "gles2/program_cache_vita.h"
#include "gles2/vita_compiler.h"
#include "gles2/vita_upload_completion.h"

// 1 when the linked vitaGL archive is one whose compressed uploads read the caller's bytes after the call
// (TEXTURE_UPLOADS_SPEEDHACK=1), recognised by libs/rhi/cmake/vitagl_identity.cmake: such an archive needs the
// direct uploader and its completion (vita_compressed_uploader.h). 0 keeps the stock upload path.
#ifndef JSRF_VITAGL_DIRECT_SOURCE_VERIFIED
#define JSRF_VITAGL_DIRECT_SOURCE_VERIFIED 0
#endif

namespace rhi::gles2 {
namespace {

// The Vita's screen (spec M13 §1).
constexpr int kWidth = 960;
constexpr int kHeight = 544;

// xplat/profile.h requires renderer ownership before worker startup and after
// worker joins. Keep PERF alive through context teardown and unwind failures;
// VitaGL's HAVE_CPU_TRACER owns frame synchronization in its swap path.
class CpuProfileLifetime {
public:
    CpuProfileLifetime() = default;
    CpuProfileLifetime(const CpuProfileLifetime&) = delete;
    CpuProfileLifetime& operator=(const CpuProfileLifetime&) = delete;
    CpuProfileLifetime(CpuProfileLifetime&& other) noexcept
        : active_(std::exchange(other.active_, false)) {}
    ~CpuProfileLifetime() {
#if defined(JSRF_ENABLE_RAZOR) && !defined(JSRF_RAZOR_GPU_TRACE)
        if (active_) xplat::profile_shutdown();
#endif
    }
    bool initialize(std::string& err) {
#if defined(JSRF_ENABLE_RAZOR) && !defined(JSRF_RAZOR_GPU_TRACE)
        const int result = xplat::profile_initialize();
        if (result < 0) {
            char message[80];
            std::snprintf(message, sizeof(message), "CPU PERF initialization failed (0x%08x)",
                          static_cast<unsigned int>(result));
            err = message;
            return false;
        }
        active_ = true;
#else
        (void)err;
#endif
        return true;
    }
private:
    bool active_ = false;
};

// vitaGL has no call that ends it (vitaGL.h): the display stays vitaGL's until the application exits.
class VitaGlContext : public GlContext {
public:
    VitaGlContext(CpuProfileLifetime profile, ProgramCacheLog log, bool defer)
        : profile_(std::move(profile)), log_(std::move(log)), defer_(defer) {
        load_vita_shader_index(plan_index_);
    }
    // vitaGL must be initialized first: the completion allocates from its pools.
    bool initialize_uploads(std::string& err) {
        return !JSRF_VITAGL_DIRECT_SOURCE_VERIFIED || upload_completion_.initialize(err);
    }
    const UploadCompletion* upload_completion() override {
        return JSRF_VITAGL_DIRECT_SOURCE_VERIFIED ? &upload_completion_ : nullptr;
    }
    void* proc_address(const char* name) override { return vglGetProcAddress(name); }
    void swap() override {
        const xplat::ProfileScope profile("vitaGL swap and GPU waits");
        vglSwapBuffers(GL_FALSE); // GL_FALSE: no common dialog is drawn over the frame.
    }
    void drawable_size(int& width, int& height) override {
        width = kWidth;
        height = kHeight;
    }
    const char* name() const override { return "vitagl"; }
    DriverTraits traits() const override { return kVitaGlDriver; }
    uint32_t load_cached_program(const std::string& identity) override { return load_vita_program(identity, log_); }
    void save_cached_program(uint32_t program, const std::string& identity) override {
        save_vita_program(program, identity, log_);
    }
    bool defer_vertex_compilation() const override { return defer_; }
    bool queue_shader_plan(const ShaderPlan& plan) override { return queue_vita_shader_plan(plan, plan_index_, log_); }
    bool next_shader_plan(ShaderPlan& plan) override {
        return next_vita_shader_plan(plan, plan_index_, log_);
    }
    void shader_warmup_complete() override {
        load_vita_shader_index(plan_index_);
    }
    void shader_plan_result(bool success, const std::string& reason) override {
        const std::string text = success ? "shader warmup: pair compiled and export attempted" :
                                          "shader warmup: pair unavailable: " + reason;
        if (log_) log_(text); else std::fprintf(stderr, "%s\n", text.c_str());
    }
    void begin_shader_pair() override {
        // custom_shaders.c's postponed linker dereferences a null program
        // after compilation failure. Pair mode compiles vertex then fragment
        // immediately, preserving semantic pairing and real status checks
        // (M16 device profile note; vitaGL.h VGL_MODE_SHADER_PAIR).
        vglSetSemanticBindingMode(VGL_MODE_SHADER_PAIR);
    }
    void shader_compiler_stage(bool vertex, bool strict_vertex) override {
        vglSetupRuntimeShaderCompiler(kVitaShaderOptimization,
            vertex && strict_vertex ? GL_FALSE : kVitaShaderFastMath,
            kVitaShaderFastPrecision, kVitaShaderFastInt);
    }
    void end_shader_pair() override {
        shader_compiler_stage(false, false);
        vglSetSemanticBindingMode(VGL_MODE_POSTPONED);
    }
private:
    // First member is destroyed last. The renderer owner joins workers before
    // destroying this context (xplat/profile.h's shutdown contract).
    CpuProfileLifetime profile_;
    ProgramCacheLog log_;
    bool defer_ = false;
    ShaderPlanIndex plan_index_;
    // Outlives the backend's texture store, which holds a pointer to it (gles2_backend.cpp declares the context first).
    VitaUploadCompletion upload_completion_;
};

}  // namespace

std::unique_ptr<GlContext> create_context(xplat_window*, const GpuOptions& options, std::string& err) {
    if (options.vita_free_ram_bytes > INT_MAX) {
        err = "vitaGL remaining-RAM budget exceeds its signed threshold";
        return nullptr;
    }
    CpuProfileLifetime profile;
    if (!profile.initialize(err)) return nullptr;
    // legacy_pool_size 0: the backend never uses vitaGL's immediate-mode emulation. No multisampling: the Xbox frame is
    // 640x480 without it.
    // Installed vitaGL returns whether it clamped the resolution, not whether
    // initialization succeeded (Vita notes, device validation on 2026-10-09).
    // Its normal 960x544 return is GL_FALSE; rejecting it exits a live context.
    (void)vglInitExtended(0, kWidth, kHeight, int(options.vita_free_ram_bytes), SCE_GXM_MULTISAMPLE_NONE);
    vglSetupRuntimeShaderCompiler(kVitaShaderOptimization, kVitaShaderFastMath,
                                  kVitaShaderFastPrecision, kVitaShaderFastInt);
    // M15-D6: the kernel's 59.94 Hz source owns guest pacing and callbacks.
    // Disable the driver's additional display wait (Vita notes section 3.5);
    // GPU completion and display-queue synchronization still belong to vitaGL.
    vglWaitVblankStart(GL_FALSE);
    auto context = std::make_unique<VitaGlContext>(std::move(profile), options.log, options.defer_vertex_compilation);
    if (!context->initialize_uploads(err)) return nullptr;
    return context;
}

}  // namespace rhi::gles2
