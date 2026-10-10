#include <vitaGL.h>
#include <psp2/gxm.h>
#include "gles2/vita_compressed_upload.h"
#include <cstdlib>
#include <cstring>

namespace {
int drains = 0, uploads = 0, failure = 0;
const unsigned char source[] = {1, 2, 3};
void require(bool value) { if (!value) std::abort(); }
}
int sceGxmTransferFinish() {
    ++drains;
    return drains == failure ? -123 : 0;
}
extern "C" void __real_glCompressedTexImage2D(GLenum target, GLint level, GLenum format, GLsizei width,
    GLsizei height, GLint border, GLsizei size, const void* bytes) {
    require(drains == 1);
    require(target == 7 && level == 2 && format == 9 && width == 8 && height == 4 && border == 0 &&
            size == 3 && bytes == source);
    ++uploads;
}
int main(int argc, char** argv) {
    require(argc == 2);
    failure = std::strcmp(argv[1], "before") == 0 ? 1 : std::strcmp(argv[1], "after") == 0 ? 2 : 0;
    __wrap_glCompressedTexImage2D(7, 2, 9, 8, 4, 0, 3, source);
    require(rhi::gles2::compressed_upload_status() == (failure ? -123 : 0));
    require(drains == (failure == 1 ? 1 : 2));
    require(uploads == (failure == 1 ? 0 : 1));
    if (failure) {
        // An error is sticky: no subsequent mip may free/reallocate pending storage.
        __wrap_glCompressedTexImage2D(7, 2, 9, 8, 4, 0, 3, source);
        require(drains == failure && uploads == (failure == 1 ? 0 : 1));
        require(rhi::gles2::compressed_upload_status() == -123);
    }
}
