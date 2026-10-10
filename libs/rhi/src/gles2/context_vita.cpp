// The GLES2 backend's context on the PS Vita (gl_context.h): vitaGL, which implements OpenGL ES 2.0 on sceGxm and
// compiles GLSL at run time by translating it to Cg for vitaShaRK (libshacccg.suprx, which the user installs on the
// device; vitaGL.h). The installed SDL3 has no Vita GL driver (its SDL_vitagl*.c objects are empty), so vitaGL owns the
// display here and the xplat window is only the event pump's (libs/xplat/src/vita/window.cpp).
#include <vitaGL.h>

#include "gles2/gl_context.h"

namespace rhi::gles2 {
namespace {

// The Vita's screen (spec M13 §1).
constexpr int kWidth = 960;
constexpr int kHeight = 544;

// vglInitExtended's RAM threshold (vitaGL.h): how much user RAM vitaGL leaves out of its own memory pools, for the
// application's allocations. 16 MB is enough for the smoke app (apps/vita_smoke); the game's launcher must size it from
// its own remaining-RAM budget after the fully backed 161 MiB guest block and newlib heap (M15-D4).
constexpr int kRamThreshold = 16 * 1024 * 1024;

// vitaGL has no call that ends it (vitaGL.h): the display stays vitaGL's until the application exits.
class VitaGlContext : public GlContext {
public:
    void* proc_address(const char* name) override { return vglGetProcAddress(name); }
    void swap() override { vglSwapBuffers(GL_FALSE); }   // GL_FALSE: no common dialog is drawn over the frame
    void drawable_size(int& width, int& height) override {
        width = kWidth;
        height = kHeight;
    }
    const char* name() const override { return "vitagl"; }
    DriverTraits traits() const override { return kVitaGlDriver; }
};

}  // namespace

std::unique_ptr<GlContext> create_context(xplat_window*, std::string& err) {
    // legacy_pool_size 0: the backend never uses vitaGL's immediate-mode emulation. No multisampling: the Xbox frame is
    // 640x480 without it.
    if (!vglInitExtended(0, kWidth, kHeight, kRamThreshold, SCE_GXM_MULTISAMPLE_NONE)) {
        err = "vglInitExtended failed";
        return nullptr;
    }
    // Swap at the display's refresh. The desktop swaps without waiting (context_sdl.cpp), because there a waiting swap
    // ran against the host's own 59.94 Hz pacing and gave 40 fps at the title; how the Vita paces is still to be
    // decided (docs/superpowers/notes/2026-10-07-gles2-vita-notes.md, open problems).
    vglWaitVblankStart(GL_TRUE);
    return std::make_unique<VitaGlContext>();
}

}  // namespace rhi::gles2
