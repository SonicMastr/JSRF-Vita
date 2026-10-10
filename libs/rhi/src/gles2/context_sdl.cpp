// The GLES2 backend's context on a desktop (gl_context.h): an OpenGL ES 2.0 context SDL3 makes on the xplat window. The
// window must have been created with XPLAT_WINDOW_OPENGL_ES, which sets SDL's GL attributes to ES 2.0 before the window
// exists (some platforms pick the pixel format with the window). Asking for ES rather than desktop GL keeps the API and
// the shading language (GLSL ES 1.00) the Vita's, so the desktop tests check what the Vita runs. Windows drivers make it
// through WGL_EXT_create_context_es2_profile.
#include <SDL3/SDL.h>
#include <xplat/xplat.h>

#include "gles2/gl_context.h"

namespace rhi::gles2 {
namespace {

class SdlGlContext : public GlContext {
public:
    SdlGlContext(SDL_Window* window, SDL_GLContext context) : window_(window), context_(context) {}
    ~SdlGlContext() override { SDL_GL_DestroyContext(context_); }

    void* proc_address(const char* name) override { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name)); }
    void swap() override { SDL_GL_SwapWindow(window_); }
    void drawable_size(int& width, int& height) override { SDL_GetWindowSizeInPixels(window_, &width, &height); }
    const char* name() const override { return "opengles2"; }
    DriverTraits traits() const override { return kDesktopDriver; }

private:
    SDL_Window* window_;
    SDL_GLContext context_;
};

}  // namespace

std::unique_ptr<GlContext> create_context(xplat_window* window, const GpuOptions&, std::string& err) {
    auto* sdl_window = static_cast<SDL_Window*>(xplat_window_native(window));
    if (!sdl_window || (SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_OPENGL) == 0) {
        err = "the window was not created with XPLAT_WINDOW_OPENGL_ES";
        return nullptr;
    }
    SDL_GLContext context = SDL_GL_CreateContext(sdl_window);   // also makes it current
    if (!context) {
        err = std::string("SDL_GL_CreateContext (OpenGL ES 2.0): ") + SDL_GetError();
        return nullptr;
    }
    // Swap without waiting for the display: the host paces frames by its own vblank source (spec M3a §4.6), and a
    // swap that blocks until the display's refresh runs the render loop out of step with it (with interval 1 the
    // title read 40 fps instead of 59.94 in jsrf.exe --renderer gles2). A driver that refuses is not an error.
    SDL_GL_SetSwapInterval(0);
    return std::make_unique<SdlGlContext>(sdl_window, context);
}

}  // namespace rhi::gles2
