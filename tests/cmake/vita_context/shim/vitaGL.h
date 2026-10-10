#pragma once
// Only the SDK entry points used by context_vita.cpp. This shim exercises the
// real frontend on a desktop, without linking a graphics driver.
using GLboolean = unsigned char;
constexpr GLboolean GL_FALSE = 0;
constexpr GLboolean GL_TRUE = 1;
enum SceGxmMultisampleMode { SCE_GXM_MULTISAMPLE_NONE = 0 };
enum shark_opt { SHARK_OPT_SLOW, SHARK_OPT_SAFE, SHARK_OPT_DEFAULT, SHARK_OPT_FAST, SHARK_OPT_UNSAFE };
void vglSetupRuntimeShaderCompiler(shark_opt level, int fast_math, int fast_precision, int fast_int);
GLboolean vglInitExtended(int pool, int width, int height, int remaining_ram,
                         SceGxmMultisampleMode msaa);
void* vglGetProcAddress(const char* name);
void vglSwapBuffers(GLboolean dialog);
void vglWaitVblankStart(GLboolean wait);
