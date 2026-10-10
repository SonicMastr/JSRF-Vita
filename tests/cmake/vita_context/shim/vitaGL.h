#pragma once
// Only the SDK entry points used by context_vita.cpp. This shim exercises the
// real frontend on a desktop, without linking a graphics driver.
using GLboolean = unsigned char;
constexpr GLboolean GL_FALSE = 0;
constexpr GLboolean GL_TRUE = 1;
enum SceGxmMultisampleMode { SCE_GXM_MULTISAMPLE_NONE = 0 };
GLboolean vglInitExtended(int pool, int width, int height, int remaining_ram,
                         SceGxmMultisampleMode msaa);
void* vglGetProcAddress(const char* name);
void vglSwapBuffers(GLboolean dialog);
void vglWaitVblankStart(GLboolean wait);
