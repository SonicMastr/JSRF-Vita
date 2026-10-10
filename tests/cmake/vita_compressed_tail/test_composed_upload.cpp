// Compose the actual GL uploader and mip-tail SDK wrappers. A successful
// outer drain must not conceal a failed inner wait (M15 driver notes).
#include <vitaGL.h>
#include <psp2/gxm.h>
#include "gles2/vita_compressed_upload.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
int drains = 0, uploads = 0, scenes_finished = 0, failure = 0;
bool outer_also_fails = false;
std::array<unsigned char, 8> source{{1, 2, 3, 4, 5, 6, 7, 8}}, destination{};
void require(bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "%s\n", message); std::exit(1); }
}
}
void glFinish() { ++scenes_finished; }
int sceGxmTransferFinish() {
    ++drains;
    if (drains == failure) return -123;
    return outer_also_fails && drains == 3 ? -456 : 0;
}
extern "C" int __real_sceGxmTransferCopy(uint32_t, uint32_t, uint32_t, uint32_t, SceGxmTransferColorKeyMode,
    SceGxmTransferFormat, SceGxmTransferType, const void*, uint32_t, uint32_t, int32_t,
    SceGxmTransferFormat, SceGxmTransferType, void*, uint32_t, uint32_t, int32_t,
    SceGxmSyncObject*, uint32_t, const SceGxmNotification*) {
    require(false, "The small mip should use the guarded CPU repair");
    return 0;
}
extern "C" void __real_glCompressedTexImage2D(GLenum target, GLint level, GLenum format, GLsizei width,
    GLsizei height, GLint border, GLsizei size, const void* bytes) {
    require(target == 7 && level == 2 && format == 9 && width == 2 && height == 2 && border == 0 &&
            size == 8 && bytes == source.data(), "Upload arguments changed");
    ++uploads;
    const int result = __wrap_sceGxmTransferCopy(0, 0, 0, 0, SCE_GXM_TRANSFER_COLORKEY_NONE,
        SCE_GXM_TRANSFER_FORMAT_RAW64, SCE_GXM_TRANSFER_LINEAR, bytes, 0, 0, 2,
        SCE_GXM_TRANSFER_FORMAT_RAW64, SCE_GXM_TRANSFER_SWIZZLED, destination.data(), 0, 0, 2,
        nullptr, 0, nullptr);
    require(result == (failure == 2 ? -123 : 0), "Unexpected inner wait result");
    // The installed driver returns void and ignores that result.
}
int main(int argc, char** argv) {
    require(argc == 2, "Expected the scenario name");
    outer_also_fails = std::strcmp(argv[1], "both") == 0;
    failure = std::strcmp(argv[1], "inner") == 0 || outer_also_fails ? 2 : 0;
    destination.fill(0xA5);
    __wrap_glCompressedTexImage2D(7, 2, 9, 2, 2, 0, 8, source.data());
    require(drains == 3 && uploads == 1 && scenes_finished == 1, "Composed wrapper was not exercised");
    if (failure) {
        for (unsigned char byte : destination) require(byte == 0xA5, "Failed wait wrote mip bytes");
        require(rhi::gles2::compressed_upload_status() == -123, "Outer success hid the inner failure");
        __wrap_glCompressedTexImage2D(7, 2, 9, 2, 2, 0, 8, source.data());
        require(drains == 3 && uploads == 1, "A later upload ran after the sticky failure");
    } else {
        require(destination == source, "Successful small mip was not copied");
        require(rhi::gles2::compressed_upload_status() == 0, "Successful upload reported an error");
    }
}
