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
// its own budget, the 96 MB guest block among it (spec M13 §3, M15).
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
};

}  // namespace

std::unique_ptr<GlContext> create_context(xplat_window*, std::string& err) {
    // legacy_pool_size 0: the backend never uses vitaGL's immediate-mode emulation. No multisampling: the Xbox frame is
    // 640x480 without it.
    if (!vglInitExtended(0, kWidth, kHeight, kRamThreshold, SCE_GXM_MULTISAMPLE_NONE)) {
        err = "vglInitExtended failed (is libshacccg.suprx installed?)";
        return nullptr;
    }
    vglWaitVblankStart(GL_TRUE);   // swap at the display's refresh, as on the desktop
    return std::make_unique<VitaGlContext>();
}

}  // namespace rhi::gles2
