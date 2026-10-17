// The Vita upload completion (libs/rhi/src/gles2/vita_upload_completion.cpp) on a fake vitaGL, with the real direct
// uploader and texture store above it: the readback pixel's lifetime, the wait's read binding and its restoration,
// allocation failures, and the order in which a direct upload's source is copied, read and freed.
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "fake_vitagl.h"
#include "gles2/gl_api.h"
#include "gles2/texture_store.h"
#include "gles2/vita_compressed_uploader.h"
#include "gles2/vita_upload_completion.h"

namespace {
namespace gl = rhi::gl;
using namespace rhi;
using namespace rhi::gles2;

void require(bool value, const std::string& what) {
    if (!value) throw std::runtime_error(what);
}

gl::GLenum RHI_GL_APIENTRY get_error() {
    const gl::GLenum error = fake.pending_error;
    fake.pending_error = 0;
    return error;
}
void RHI_GL_APIENTRY finish() { fake.events.push_back("finish"); }
void RHI_GL_APIENTRY compressed_tex_image(gl::GLenum, gl::GLint, gl::GLenum, gl::GLsizei width, gl::GLsizei height,
                                          gl::GLint, gl::GLsizei size, const void* data) {
    require(width == 4 && height == 4 && size == 8, "one 4x4 BC1 level");
    require(reinterpret_cast<uintptr_t>(data) % 16 == 0 && fake.live_allocations == 2,
            "the upload reads a 16-byte aligned owned source beside the readback pixel");
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (unsigned i = 8; i < 16; ++i) require(bytes[i] == 0, "the source's padding is zero");
    fake.upload_source = data;
    fake.upload_bytes.assign(bytes, bytes + 8);
    fake.readbacks_at_upload = fake.readbacks;
    fake.events.push_back("upload");
}
void RHI_GL_APIENTRY gen_textures(gl::GLsizei count, gl::GLuint* ids) {
    for (gl::GLsizei i = 0; i < count; ++i) ids[i] = gl::GLuint(i + 1);
}
void RHI_GL_APIENTRY delete_textures(gl::GLsizei, const gl::GLuint*) {
    require(fake.live_allocations == 1, "the readback pixel outlives the texture store's objects");
}
void RHI_GL_APIENTRY active_texture(gl::GLenum) {}
void RHI_GL_APIENTRY bind_texture(gl::GLenum, gl::GLuint) {}

gl::Functions functions() {
    gl::Functions f{};
    f.GetError = get_error;
    f.Finish = finish;
    f.CompressedTexImage2D = compressed_tex_image;
    f.GenTextures = gen_textures;
    f.DeleteTextures = delete_textures;
    f.ActiveTexture = active_texture;
    f.BindTexture = bind_texture;
    return f;
}

void reset() {
    const unsigned live = fake.live_allocations;
    fake = FakeVitaGl{};
    fake.live_allocations = live;
}

DirectUploadOptions direct(const VitaUploadCompletion& completion) {
    DirectUploadOptions options;
    options.completion = &completion;
    options.read_framebuffer = 99;   // the back buffer
    return options;
}

void initialization_allocates_one_pixel() {
    reset();
    std::string err;
    {
        VitaUploadCompletion completion;
        fake.fail_allocate = true;
        require(!completion.initialize(err) && !err.empty(), "a failed pixel allocation fails initialization");
        require(fake.live_allocations == 0, "nothing allocated");
        require(!completion.wait(99, err), "an uninitialized completion cannot wait");
        fake.fail_allocate = false;
        require(completion.initialize(err), "initialization: " + err);
        require(fake.live_allocations == 1, "one readback pixel");
    }
    require(fake.live_allocations == 0, "the pixel is freed with the completion");
}

void wait_restores_the_read_binding() {
    reset();
    std::string err;
    VitaUploadCompletion completion;
    require(completion.initialize(err), "initialization: " + err);
    require(completion.wait(99, err), "wait: " + err);
    require(fake.readbacks == 1 && fake.read_binding == 77 && fake.draw_binding == 88, "binding restored after a wait");
    fake.fail_readback = true;
    require(!completion.wait(99, err) && err.find("readback") != std::string::npos, "a failed readback is reported");
    require(fake.read_binding == 77, "binding restored after a failed readback");
    fake.fail_readback = false;
    fake.fail_restore = true;
    err.clear();
    require(!completion.wait(99, err) && err.find("restoring") != std::string::npos, "a failed restore is reported");
    fake.fail_restore = false;
    fake.fail_query = true;
    const unsigned readbacks = fake.readbacks;
    require(!completion.wait(99, err) && fake.readbacks == readbacks, "a failed binding query stops the wait");
    fake.fail_query = false;
    // Source allocations are bounded and whole 16-byte granules; refusals never reach vglMemalign.
    const unsigned live = fake.live_allocations;
    require(!completion.allocate_source(0) && !completion.allocate_source(24) &&
            !completion.allocate_source(kDirectUploadSourceLimit + 16), "out-of-bounds sources are refused");
    require(fake.live_allocations == live, "refused sources allocate nothing");
}

void failed_source_allocation_submits_nothing() {
    reset();
    std::string err;
    VitaUploadCompletion completion;
    require(completion.initialize(err), "initialization: " + err);
    const gl::Functions gl = functions();
    VitaCompressedUploader uploader(gl, direct(completion));
    const uint8_t block[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    fake.fail_allocate = true;
    require(!uploader.upload(TextureDesc{TextureFormat::BC1, 4, 4, 1}, 0, block, sizeof block, err),
            "an upload without a source fails");
    require(!fake.upload_source && uploader.quarantined_bytes() == 0 && fake.live_allocations == 1,
            "nothing was submitted or kept");
}

void pixel_outlives_the_texture_store() {
    reset();
    std::string err;
    VitaUploadCompletion completion;
    require(completion.initialize(err), "initialization: " + err);
    const gl::Functions gl = functions();
    {
        TextureStore store(gl, false);
        require(store.enable_direct_uploads(direct(completion), err), "enable: " + err);
        require(store.create(TextureCreate{1, TextureDesc{TextureFormat::BC1, 4, 4, 1}}, err), "create: " + err);
    }
    require(fake.live_allocations == 1, "the store's destruction left the completion's pixel alone");
}

void store_uploads_copy_and_free_after_completion() {
    reset();
    std::string err;
    VitaUploadCompletion completion;
    require(completion.initialize(err), "initialization: " + err);
    const gl::Functions gl = functions();
    TextureStore store(gl, false);
    require(store.enable_direct_uploads(direct(completion), err), "enable: " + err);
    require(store.create(TextureCreate{1, TextureDesc{TextureFormat::BC1, 4, 4, 1}}, err), "create: " + err);
    for (const uint8_t first : {uint8_t(0x10), uint8_t(0x20)}) {
        auto pixels = std::make_shared<std::vector<uint8_t>>();
        for (uint8_t i = 0; i < 8; ++i) pixels->push_back(uint8_t(first + i));
        const std::vector<uint8_t> original = *pixels;
        require(store.upload(TextureUpdate{1, 0, {0, 8}, pixels}, {}, err), "upload: " + err);
        require(*pixels == original, "the caller's bytes are untouched");
        require(!fake.upload_source && fake.live_allocations == 1, "the source was freed after its upload completed");
        require(fake.read_binding == 77 && fake.draw_binding == 88, "bindings restored");
    }
    require(fake.readbacks == 4, "one wait before and one after each upload");
    const std::vector<std::string> expected = {"finish", "bind read 99", "readback", "bind read 77", "allocate 16",
                                               "upload", "bind read 99", "readback", "bind read 77", "free"};
    require(std::vector<std::string>(fake.events.end() - long(expected.size()), fake.events.end()) == expected,
            "the second upload's order");
}

}  // namespace

int main() {
    try {
        initialization_allocates_one_pixel();
        wait_restores_the_read_binding();
        failed_source_allocation_submits_nothing();
        pixel_outlives_the_texture_store();
        store_uploads_copy_and_free_after_completion();
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
    if (fake.live_allocations != 0) {
        std::cerr << "FAIL " << fake.live_allocations << " vitaGL allocations leaked\n";
        return 1;
    }
    std::cout << "PASS Vita upload completion: pixel, read binding, allocation failures, store upload order\n";
    return 0;
}
