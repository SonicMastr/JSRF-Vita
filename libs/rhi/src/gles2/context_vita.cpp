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
#include "gles2/vita_data_pool.h"
#include "gles2/vita_compressed_upload.h"

#if JSRF_VITAGL_POOL_VERIFIED
// Linker wrapping applies to the verified archive's external pool references.
// vgl.o retains the original allocation in its purge list, so an aligned
// interior payload does not change ownership or reclamation (Vita notes).
extern "C" void* __real_vgl_reserve_data_pool(uint32_t size);
extern "C" void* __wrap_vgl_reserve_data_pool(uint32_t size) {
    return rhi::gles2::reserve_aligned_vita_data(__real_vgl_reserve_data_pool, size);
}
#endif

namespace rhi::gles2 {
namespace {

// The Vita's screen (spec M13 §1).
constexpr int kWidth = 960;
constexpr int kHeight = 544;

// vitaGL has no call that ends it (vitaGL.h): the display stays vitaGL's until the application exits.
class VitaGlContext : public GlContext {
public:
    VitaGlContext(ProgramCacheLog log, bool defer) : log_(std::move(log)), defer_(defer) {
        if (defer_) load_vita_shader_index(plan_index_);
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
    int texture_upload_status() const override {
#if JSRF_VITAGL_POOL_VERIFIED
        return compressed_upload_status();
#else
        return 0;
#endif
    }
    uint32_t load_cached_program(const std::string& identity) override { return load_vita_program(identity, log_); }
    void save_cached_program(uint32_t program, const std::string& identity) override {
        save_vita_program(program, identity, log_);
    }
    bool defer_vertex_compilation() const override { return defer_; }
    bool queue_shader_plan(const ShaderPlan& plan) override { return queue_vita_shader_plan(plan, plan_index_, log_); }
    bool next_shader_plan(ShaderPlan& plan) override {
        return defer_ && next_vita_shader_plan(plan, plan_index_, log_);
    }
    void shader_warmup_complete() override {
        if (defer_) load_vita_shader_index(plan_index_);
    }
    void shader_plan_result(bool success, const std::string& reason) override {
        const std::string text = success ? "shader warmup: pair compiled and export attempted" :
                                          "shader warmup: CPU fallback retained: " + reason;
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
    ProgramCacheLog log_;
    bool defer_ = false;
    ShaderPlanIndex plan_index_;
};

}  // namespace

std::unique_ptr<GlContext> create_context(xplat_window*, const GpuOptions& options, std::string& err) {
    if (options.vita_free_ram_bytes > INT_MAX) {
        err = "vitaGL remaining-RAM budget exceeds its signed threshold";
        return nullptr;
    }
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
    return std::make_unique<VitaGlContext>(options.log, options.defer_vertex_compilation);
}

}  // namespace rhi::gles2
