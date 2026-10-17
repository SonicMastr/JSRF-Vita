// A fake vitaGL for vita_upload_completion.cpp: allocations from the C++ heap, a read framebuffer binding, and a
// readback that checks it reads the requested framebuffer and that a live upload source still holds its bytes.
#include <vitaGL.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>

#include "fake_vitagl.h"

FakeVitaGl fake;

namespace {
void expect(bool value, const char* what) {
    if (value) return;
    std::cerr << "FAIL fake vitaGL: " << what << '\n';
    std::exit(1);
}
}  // namespace

extern "C" GLenum glGetError(void) {
    const GLenum error = fake.pending_error;
    fake.pending_error = 0;
    return error;
}

extern "C" void glGetIntegerv(GLenum pname, GLint* data) {
    expect(pname == GL_READ_FRAMEBUFFER_BINDING, "the wait queries only the read framebuffer binding");
    *data = GLint(fake.read_binding);
    if (fake.fail_query) fake.pending_error = 0x0502;
}

extern "C" void glBindFramebuffer(GLenum target, GLuint framebuffer) {
    expect(target == GL_READ_FRAMEBUFFER, "the wait binds only the read framebuffer");
    fake.read_binding = framebuffer;
    fake.events.push_back("bind read " + std::to_string(framebuffer));
    if (fake.fail_restore && framebuffer == 77) fake.pending_error = 0x0502;
}

extern "C" void vglReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type,
                              GLvoid* data) {
    expect(x == 0 && y == 0 && width == 1 && height == 1, "the wait reads one pixel at the origin");
    expect(format == GL_RGBA && type == GL_UNSIGNED_BYTE && data, "the wait reads RGBA8 into its pixel");
    expect(fake.read_binding == 99 && fake.draw_binding == 88, "the wait reads the back buffer, draw binding kept");
    if (fake.upload_source)
        expect(std::equal(fake.upload_bytes.begin(), fake.upload_bytes.end(),
                          static_cast<const uint8_t*>(fake.upload_source)),
               "an upload source changed before its upload completed");
    ++fake.readbacks;
    fake.events.push_back("readback");
    if (fake.fail_readback) fake.pending_error = 0x0502;
}

extern "C" void* vglMemalign(uint32_t alignment, uint32_t size) {
    expect(alignment == 16, "allocations are 16-byte aligned");
    if (fake.fail_allocate) return nullptr;
    ++fake.live_allocations;
    fake.events.push_back("allocate " + std::to_string(size));
    return ::operator new(size, std::align_val_t(16));
}

extern "C" void vglFree(void* addr) {
    expect(addr && fake.live_allocations, "vglFree of a live block");
    if (addr == fake.upload_source) {
        // The readbacks before and after the upload: the second is the one that waits for its transfer.
        expect(fake.readbacks >= fake.readbacks_at_upload + 1, "an upload source was freed before a later wait");
        fake.upload_source = nullptr;
    }
    --fake.live_allocations;
    fake.events.push_back("free");
    ::operator delete(addr, std::align_val_t(16));
}
