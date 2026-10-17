#pragma once
// The part of vitaGL.h (VitaSDK's, ed51b21) that libs/rhi/src/gles2/vita_upload_completion.cpp uses. Like the real
// header it defines the GL types as macros, so a source that also includes gl_api.h fails to build here as it would on
// the Vita. The functions are fake_vitagl.cpp's.
#include <cstddef>
#include <cstdint>

#define GLenum uint32_t
#define GLint int32_t
#define GLuint uint32_t
#define GLsizei int32_t
#define GLvoid void

#define GL_NO_ERROR 0
#define GL_UNSIGNED_BYTE 0x1401
#define GL_RGBA 0x1908
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA

extern "C" {
GLenum glGetError(void);
void glGetIntegerv(GLenum pname, GLint* data);
void glBindFramebuffer(GLenum target, GLuint framebuffer);
void vglReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid* data);
void* vglMemalign(uint32_t alignment, uint32_t size);
void vglFree(void* addr);
}
