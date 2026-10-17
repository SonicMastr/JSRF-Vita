#pragma once
#include <cstddef>
#include <cstdint>
// Where the GLES2 backend's OpenGL ES 2.0 context comes from (spec M13 §3, M15). One implementation per platform, each in
// its own file:
//   - context_sdl.cpp, desktops: an ES 2.0 context SDL3 makes on an xplat window created with XPLAT_WINDOW_OPENGL_ES;
//   - context_vita.cpp, the PS Vita: vitaGL on the 960x544 display (the installed SDL3 has no Vita GL support).
#include <memory>
#include <string>

#include "gles2/gl_driver.h"
#include "gles2/shader_plan.h"

struct xplat_window;
namespace rhi { struct GpuOptions; }

namespace rhi::gles2 {

// The completion of a driver's deferred texture uploads, for direct compressed uploads (vita_compressed_uploader.h).
// A vitaGL archive built with TEXTURE_UPLOADS_SPEEDHACK=1 has the GPU copy a compressed level from the caller's bytes
// after glCompressedTexImage2D returns, and glFinish does not wait for that copy (ed51b21 gpu_utils.c,
// gpu_alloc_compressed_texture). The uploader therefore hands the driver bytes this owner allocated, and frees them
// only after wait() returns. The Vita implements it (vita_upload_completion.h); it names no GL type, because
// vitaGL.h defines the GL types as macros (gl_api.h).
// The largest GPU-readable source copy of one level: 1 MiB, the cap the device runs used, inside vitaGL's existing
// heap (2026-10-13-m16-vitagl-only.md). A 512x512 BC2 level (256 KiB) fits; a larger level fails visibly.
constexpr size_t kDirectUploadSourceLimit = size_t(1) << 20;

class UploadCompletion {
public:
    virtual ~UploadCompletion() = default;
    // Returns once every upload the driver has queued has finished writing, through a public call that waits for the
    // driver's transfers: a one-pixel read of framebuffer `read_framebuffer`. Leaves every GL binding as it found it.
    // False with `err` set when a GL call reports an error.
    virtual bool wait(uint32_t read_framebuffer, std::string& err) const = 0;
    // `bytes` (a multiple of 16) of memory the GPU can read, 16-byte aligned; nullptr when none is left.
    virtual void* allocate_source(size_t bytes) const = 0;
    virtual void free_source(void* source) const = 0;
};

class GlContext {
public:
    virtual ~GlContext() = default;
    // The address of a GL entry point ("glClear"), nullptr when there is none. Valid while the context lives.
    virtual void* proc_address(const char* name) = 0;
    // Shows the default framebuffer, waiting for the display when the platform paces it (vsync).
    virtual void swap() = 0;
    // The default framebuffer's size in pixels.
    virtual void drawable_size(int& width, int& height) = 0;
    // For the log and Backend::name(): "opengles2" on a desktop, "vitagl" on the Vita.
    virtual const char* name() const = 0;
    // What the backend must know about the driver behind the context (gl_driver.h).
    virtual DriverTraits traits() const = 0;
    // The driver's upload completion when its archive is verified for direct compressed uploads
    // (JSRF_VITAGL_DIRECT_SOURCE_VERIFIED, libs/rhi/CMakeLists.txt); nullptr otherwise, and on every desktop, where
    // glCompressedTexImage2D has finished with the caller's bytes when it returns. Lives as long as the context.
    virtual const UploadCompletion* upload_completion() { return nullptr; }
    // Optional platform cache. A miss returns zero and Programs compiles from its source; desktops default to misses.
    virtual uint32_t load_cached_program(const std::string&) { return 0; }
    virtual void save_cached_program(uint32_t, const std::string&) {}
    // Vita gameplay imports cached NV2A and specialized stage pairs. A miss
    // queues its exact profile for startup. GPU-only NV2A draws fail explicitly
    // until that pair is ready; generic fragment fallback is independent.
    virtual bool defer_vertex_compilation() const { return false; }
    virtual bool queue_shader_plan(const ShaderPlan&) { return false; }
    virtual bool next_shader_plan(ShaderPlan&) { return false; }
    virtual void shader_plan_result(bool, const std::string&) {}
    virtual void shader_warmup_complete() {}
    // Platforms with postponed compilation must expose real compile failure
    // before linking a generated pair (M16 device profile note).
    virtual void begin_shader_pair() {}
    // Compiler options are stage-specific: NV2A vertex arithmetic must not
    // inherit the generic fragment program's fast-math profile (M16-D3).
    virtual void shader_compiler_stage(bool /*vertex*/, bool /*strict_vertex*/) {}
    virtual void end_shader_pair() {}
};

// Makes the platform's context and makes it current on the calling thread. nullptr with `err` set on failure.
std::unique_ptr<GlContext> create_context(xplat_window* window, const GpuOptions& options, std::string& err);

}  // namespace rhi::gles2
