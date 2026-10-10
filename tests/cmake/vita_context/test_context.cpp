#include <vitaGL.h>
#include <rhi/rhi.h>
#include "gles2/gl_context.h"
#include "gles2/program_cache_vita.h"
#include <climits>
#include <cstdio>

namespace {
int init_calls = 0;
bool arguments_match = false;
int display_wait_calls = 0;
bool waits_for_display = true;
bool compiler_configured = false;
}
void vglSetupRuntimeShaderCompiler(shark_opt level, int fast_math, int fast_precision, int fast_int) {
    compiler_configured = level == SHARK_OPT_SAFE && fast_math == GL_TRUE &&
                          fast_precision == GL_FALSE && fast_int == GL_TRUE;
}
GLboolean vglInitExtended(int pool, int width, int height, int remaining_ram,
                         SceGxmMultisampleMode msaa) {
    ++init_calls;
    arguments_match = pool == 0 && width == 960 && height == 544 &&
                      remaining_ram == (8 << 20) && msaa == SCE_GXM_MULTISAMPLE_NONE;
    // Installed vitaGL's return is the resolution-fallback flag, not success.
    return GL_FALSE;
}
void* vglGetProcAddress(const char*) { return nullptr; }
void vglSwapBuffers(GLboolean) {}
void vglWaitVblankStart(GLboolean wait) {
    ++display_wait_calls;
    waits_for_display = wait != GL_FALSE;
}
namespace rhi::gles2 {
uint32_t load_vita_program(const std::string&, const ProgramCacheLog&) { return 0; }
void save_vita_program(uint32_t, const std::string&, const ProgramCacheLog&) {}
}
int main() {
    rhi::GpuOptions options;
    options.vita_free_ram_bytes = 8u << 20;
    std::string error;
    auto context = rhi::gles2::create_context(nullptr, options, error);
    if (!context || !error.empty() || init_calls != 1 || !arguments_match) {
        std::fprintf(stderr, "Normal 960x544 initialization was rejected: %s\n", error.c_str());
        return 1;
    }
    // M15-D6: retain kernel pacing and explicitly disable vitaGL's extra wait.
    if (display_wait_calls != 1 || waits_for_display) {
        std::fprintf(stderr, "The driver display wait was not disabled\n");
        return 5;
    }
    int width = 0, height = 0;
    context->drawable_size(width, height);
    if (width != 960 || height != 544) return 2;
    if (!compiler_configured) {
        std::fprintf(stderr, "Runtime compiler still uses implicit driver defaults\n");
        return 4;
    }
    options.vita_free_ram_bytes = uint32_t(INT_MAX) + 1u;
    if (rhi::gles2::create_context(nullptr, options, error) || init_calls != 1 ||
        display_wait_calls != 1 || error.empty()) return 3;
    return 0;
}
