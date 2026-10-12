#pragma once
// What the GLES2 backend must know about the OpenGL ES 2.0 driver under it (spec M13 §3, M15), and the startup check
// that follows from it. A desktop driver is taken at its word. vitaGL, the Vita's, departs from OpenGL ES 2.0 in five
// ways that matter here; each fact below was read from the libvitaGL.a VitaSDK installs
// (/usr/local/vitasdk/arm-vita-eabi/lib/libvitaGL.a, disassembled with arm-vita-eabi-objdump; the object file is named
// with each fact, and docs/superpowers/notes/2026-10-07-gles2-vita-notes.md collects them).
// It includes neither a GL header nor gl_api.h, so context_vita.cpp can include it next to vitaGL.h, whose GL types
// are macros (gl_api.h).
#include <string>

namespace rhi::gles2 {

struct DriverTraits {
    // Whether GL_EXTENSIONS lists GL_EXT_blend_minmax for the GL_MIN and GL_MAX blend equations. vitaGL's list is a
    // fixed string (get_info.o, GL_AMD_compressed_ATC_texture ... GL_WIN_phong_shading) without it, although its
    // glBlendEquation (blending.o) accepts 0x8006-0x800B, GL_MIN and GL_MAX among them.
    bool advertises_blend_minmax = true;
    // Whether glDisable(GL_DITHER) is accepted. vitaGL's glDisable (misc.o) has no case for 0x0BD0 and sets
    // GL_INVALID_ENUM; it never dithers anyway.
    bool accepts_dither = true;
    // Whether glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS) is the driver's real limit. vitaGL's (get_info.o,
    // glGetIntegerv's 0x8DF8-0x8DFD jump table) returns the constant 16, which is not the SGX's: vitaShaRK compiles the
    // fragment program and fails it if its uniforms do not fit.
    bool reports_fragment_uniform_limit = true;
    // Whether a depth renderbuffer keeps its contents when a framebuffer attaches it again. vitaGL's
    // glFramebufferRenderbuffer (framebuffers.o) purges the framebuffer's depth and stencil on every attach, so a depth
    // buffer that moves between color targets must count as unwritten when it arrives (pass_clear.h).
    bool keeps_depth_across_attach = true;
    // custom_shaders.o places small VBO offsets in SceGxmVertexAttribute.offset;
    // every new offset then retains a patched vertex program. The M15 device
    // trace reaches OUT_OF_VERTEX_USSE_MEMORY; use draw-relative VBOs instead.
    bool patches_vertex_offsets = false;
    // M16-D3 Vita strict-profile render qualification: RCC at signed zero
    // reaches finite +/-2^64 clamps. Other drivers retain conservative ranges.
    bool supports_rcc_zero_clamp = false;
};

// A desktop OpenGL ES 2.0 driver (gles2/context_sdl.cpp).
constexpr DriverTraits kDesktopDriver{};
// vitaGL (gles2/context_vita.cpp).
constexpr DriverTraits kVitaGlDriver{false, false, false, false, true, true};

// How many vec4 uniforms the combiner pixel program declares (shaders/combiners.frag.glsl with common.glsl and
// alpha_test.glsl, as Programs compiles it): what the driver's GL_MAX_FRAGMENT_UNIFORM_VECTORS must reach.
int combiner_fragment_vectors();
// The vec4 uniforms `source` declares at file scope: a vec4 or a float counts 1, a mat4 4, an array its length times
// that; samplers count nothing (GLSL ES 1.00 §4.3.4 and Appendix A §7 count uniforms in vec4 slots).
int uniform_vectors(const char* source);

// What a driver lacks for the backend, or "" when it has everything. `extensions` is GL_EXTENSIONS and
// `max_fragment_vectors` GL_MAX_FRAGMENT_UNIFORM_VECTORS; `traits` says which of them to believe. Every message
// contains " lacks ", which tests read as the machine's shortfall rather than the backend's fault.
std::string check_driver(const DriverTraits& traits, const char* extensions, int max_fragment_vectors);

}  // namespace rhi::gles2
