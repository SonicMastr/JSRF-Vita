// Direct compressed uploads (libs/rhi/src/gles2/vita_compressed_uploader.h) and the texture store around them, against
// a fake GL table and a fake upload completion: the barrier order, the GPU-readable source's extent and lifetime, the
// quarantine of a source whose upload failed, the refusals before any allocation, and the store's sticky error.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "gles2/gl_api.h"
#include "gles2/gl_context.h"
#include "gles2/texture_store.h"
#include "gles2/vita_compressed_uploader.h"

using namespace rhi;
using namespace rhi::gles2;

namespace {

// What the fake driver saw, in order: "finish", "wait", "upload", "free", ...
std::vector<std::string> events;
gl::GLenum pending_error = 0;      // the next GetError result
const void* uploaded_from = nullptr;
std::vector<uint8_t> uploaded_bytes; // the source as the driver saw it at the call, padding included
gl::GLsizei uploaded_size = 0;
gl::GLuint next_texture = 0;
unsigned parameter_calls = 0;

gl::GLenum RHI_GL_APIENTRY get_error() {
    const gl::GLenum error = pending_error;
    pending_error = 0;
    return error;
}
void RHI_GL_APIENTRY finish() { events.push_back("finish"); }
void RHI_GL_APIENTRY compressed_tex_image(gl::GLenum, gl::GLint, gl::GLenum, gl::GLsizei, gl::GLsizei, gl::GLint,
                                          gl::GLsizei size, const void* data) {
    events.push_back("upload");
    uploaded_from = data;
    uploaded_size = size;
    const auto* bytes = static_cast<const uint8_t*>(data);
    uploaded_bytes.assign(bytes, bytes + ((size_t(size) + 15) & ~size_t(15)));
}
// A driver that refuses the upload with GL_OUT_OF_MEMORY.
void RHI_GL_APIENTRY refused_upload(gl::GLenum, gl::GLint, gl::GLenum, gl::GLsizei, gl::GLsizei, gl::GLint, gl::GLsizei,
                                    const void*) {
    events.push_back("upload");
    pending_error = gl::OUT_OF_MEMORY;
}
void RHI_GL_APIENTRY gen_textures(gl::GLsizei count, gl::GLuint* ids) {
    for (gl::GLsizei i = 0; i < count; ++i) ids[i] = ++next_texture;
}
void RHI_GL_APIENTRY delete_textures(gl::GLsizei, const gl::GLuint*) {}
void RHI_GL_APIENTRY active_texture(gl::GLenum) {}
void RHI_GL_APIENTRY bind_texture(gl::GLenum, gl::GLuint) {}
void RHI_GL_APIENTRY tex_parameter(gl::GLenum, gl::GLenum, gl::GLint) { ++parameter_calls; }

gl::Functions fake_gl() {
    gl::Functions f{};
    f.GetError = get_error;
    f.Finish = finish;
    f.CompressedTexImage2D = compressed_tex_image;
    f.GenTextures = gen_textures;
    f.DeleteTextures = delete_textures;
    f.ActiveTexture = active_texture;
    f.BindTexture = bind_texture;
    f.TexParameteri = tex_parameter;
    return f;
}

// The upload completion: allocations come from the C++ heap, 16-byte aligned like vglMemalign's.
struct FakeCompletion : UploadCompletion {
    mutable unsigned waits = 0, allocations = 0, frees = 0;
    mutable size_t allocated_size = 0;
    mutable void* live = nullptr;
    unsigned fail_wait = 0;           // the wait number that fails, 0 for none
    bool fail_allocation = false;
    bool misalign = false;            // hand out a pointer 8 bytes past an aligned block
    mutable uint32_t last_framebuffer = 0;

    bool wait(uint32_t read_framebuffer, std::string& err) const override {
        events.push_back("wait");
        last_framebuffer = read_framebuffer;
        if (++waits == fail_wait) {
            err = "the completion's readback failed";
            return false;
        }
        return true;
    }
    void* allocate_source(size_t bytes) const override {
        if (fail_allocation) return nullptr;
        ++allocations;
        allocated_size = bytes;
        auto* block = static_cast<uint8_t*>(::operator new(bytes + 16, std::align_val_t(16)));
        std::memset(block, 0xCD, bytes + 16);   // stale bytes the uploader must clear in the padding
        live = misalign ? block + 8 : block;
        return live;
    }
    void free_source(void* source) const override {
        events.push_back("free");
        CHECK(source == live);
        ++frees;
        auto* block = static_cast<uint8_t*>(source) - (misalign ? 8 : 0);
        ::operator delete(block, std::align_val_t(16));
        live = nullptr;
    }
};

void reset() {
    events.clear();
    pending_error = 0;
    uploaded_from = nullptr;
    uploaded_bytes.clear();
    uploaded_size = 0;
    parameter_calls = 0;
}

DirectUploadOptions options_for(const FakeCompletion& completion) {
    DirectUploadOptions options;
    options.completion = &completion;
    options.read_framebuffer = 7;
    return options;
}

// One whole level of `desc` whose bytes count up from `first`.
std::vector<uint8_t> level_bytes(const TextureDesc& desc, uint32_t mip, uint8_t first = 1) {
    std::vector<uint8_t> bytes(texture_level_size(desc, mip));
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = uint8_t(first + i);
    return bytes;
}

const std::vector<std::string> kOneUpload = {"finish", "wait", "upload", "wait", "free"};

}  // namespace

TEST_CASE("direct uploads: each level waits, uploads from an owned copy and frees it after the next wait") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    VitaCompressedUploader uploader(gl, options_for(completion));
    const TextureDesc desc{TextureFormat::BC1, 8, 8, 2};
    std::string err;
    for (uint32_t mip = 0; mip < 2; ++mip) {
        auto bytes = level_bytes(desc, mip);
        REQUIRE(uploader.upload(desc, mip, bytes.data(), bytes.size(), err));
        // The driver read the owned copy, never the caller's bytes, which may be reused as soon as the call returns.
        CHECK(uploaded_from != bytes.data());
        CHECK(uploaded_size == gl::GLsizei(bytes.size()));
        CHECK(std::memcmp(uploaded_bytes.data(), bytes.data(), bytes.size()) == 0);
    }
    std::vector<std::string> expected = kOneUpload;
    expected.insert(expected.end(), kOneUpload.begin(), kOneUpload.end());
    CHECK(events == expected);
    CHECK(completion.allocations == 2);
    CHECK(completion.frees == 2);
    CHECK(completion.last_framebuffer == 7);
    CHECK(uploader.quarantined_bytes() == 0);
}

TEST_CASE("direct uploads: the source is the level rounded up to 16 bytes, zero padded") {
    for (const TextureFormat format : {TextureFormat::BC1, TextureFormat::BC2}) {
        reset();
        const gl::Functions gl = fake_gl();
        FakeCompletion completion;
        VitaCompressedUploader uploader(gl, options_for(completion));
        const TextureDesc desc{format, 4, 4, 1};
        auto bytes = level_bytes(desc, 0, 0x40);
        std::string err;
        REQUIRE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
        // One 4x4 block: 8 bytes of BC1 or 16 of BC2, in a 16-byte source.
        CHECK(completion.allocated_size == 16);
        REQUIRE(uploaded_bytes.size() == 16);
        CHECK(std::memcmp(uploaded_bytes.data(), bytes.data(), bytes.size()) == 0);
        for (size_t i = bytes.size(); i < 16; ++i) CHECK(uploaded_bytes[i] == 0);
        CHECK(events == kOneUpload);
    }
}

TEST_CASE("direct uploads: a level the driver swizzles during the call gets the caller's bytes and both waits") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    VitaCompressedUploader uploader(gl, options_for(completion));
    // 12 is not a power of two: vitaGL swizzles the level on the CPU inside the call (gpu_utils.c).
    const TextureDesc desc{TextureFormat::BC2, 12, 12, 1};
    auto bytes = level_bytes(desc, 0);
    std::string err;
    REQUIRE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(uploaded_from == bytes.data());
    CHECK(completion.allocations == 0);
    CHECK(events == std::vector<std::string>{"finish", "wait", "upload", "wait"});
}

TEST_CASE("direct uploads: a failed wait before the upload stops it, with the completion's reason") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    completion.fail_wait = 1;
    VitaCompressedUploader uploader(gl, options_for(completion));
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
    auto bytes = level_bytes(desc, 0);
    std::string err;
    CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(err == "the completion's readback failed");
    CHECK(completion.allocations == 0);
    CHECK(events == std::vector<std::string>{"finish", "wait"});
}

TEST_CASE("direct uploads: a GL error already pending stops the upload before any call, and is named") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    VitaCompressedUploader uploader(gl, options_for(completion));
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
    auto bytes = level_bytes(desc, 0);
    pending_error = 0x0502;
    std::string err;
    CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(err == "compressed upload GL error 0x0502");
    CHECK(events.empty());
    CHECK(completion.allocations == 0);
}

TEST_CASE("direct uploads: a level over the source limit is refused before anything is allocated") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    DirectUploadOptions options = options_for(completion);
    options.source_limit = 15;
    VitaCompressedUploader uploader(gl, options);
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
    auto bytes = level_bytes(desc, 0);
    std::string err;
    CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(err == "compressed level exceeds the direct upload source limit");
    CHECK(events.empty());
    CHECK(completion.allocations == 0);
}

TEST_CASE("direct uploads: a source the completion cannot give, or not aligned, submits nothing") {
    for (const bool misaligned : {false, true}) {
        reset();
        const gl::Functions gl = fake_gl();
        FakeCompletion completion;
        completion.fail_allocation = !misaligned;
        completion.misalign = misaligned;
        VitaCompressedUploader uploader(gl, options_for(completion));
        const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
        auto bytes = level_bytes(desc, 0);
        std::string err;
        CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
        CHECK(uploaded_from == nullptr);
        CHECK(uploader.quarantined_bytes() == 0);
        CHECK(completion.live == nullptr);   // a misaligned block went straight back
    }
}

TEST_CASE("direct uploads: a failed wait after the upload keeps the source until a later wait succeeds") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    completion.fail_wait = 2;   // the wait after the upload
    VitaCompressedUploader uploader(gl, options_for(completion));
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
    auto bytes = level_bytes(desc, 0);
    std::string err;
    CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(completion.frees == 0);
    CHECK(uploader.quarantined_bytes() == 16);
    // While it is kept, no further upload starts.
    err.clear();
    CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(completion.allocations == 1);
    // Retiring waits again (glFinish first) and frees it only when that wait succeeds.
    events.clear();
    err.clear();
    REQUIRE(uploader.retire(err));
    CHECK(events == std::vector<std::string>{"finish", "wait", "free"});
    CHECK(completion.frees == 1);
    CHECK(uploader.quarantined_bytes() == 0);
}

TEST_CASE("direct uploads: a GL error from the upload itself keeps its source") {
    reset();
    gl::Functions gl = fake_gl();
    gl.CompressedTexImage2D = refused_upload;
    FakeCompletion completion;
    VitaCompressedUploader uploader(gl, options_for(completion));
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
    auto bytes = level_bytes(desc, 0);
    std::string err;
    CHECK_FALSE(uploader.upload(desc, 0, bytes.data(), bytes.size(), err));
    CHECK(err == "compressed upload GL error 0x0505");
    CHECK(uploader.quarantined_bytes() == 16);
    CHECK(completion.frees == 0);
    err.clear();
    CHECK(uploader.retire(err));
    CHECK(completion.frees == 1);
}

TEST_CASE("direct uploads: textures the transfer cannot define are refused by description") {
    std::string err;
    CHECK(check_direct_upload_texture({TextureFormat::RGBA8, 1, 1, 1}, err));
    CHECK(check_direct_upload_texture({TextureFormat::BC1, 16, 8, 2}, err));
    CHECK(check_direct_upload_texture({TextureFormat::BC2, 4096, 4096, 11}, err));
    const TextureDesc refused[] = {
        {TextureFormat::BC1, 0, 4, 1},                                  // zero side
        {TextureFormat::BC1, 8192, 4, 1},                               // side over 4096
        {TextureFormat::BC1, 4, 4, 0},                                  // no level
        {TextureFormat::BC1, 4096, 4096, 14},                           // more than 13 levels
        {TextureFormat::BC1, 8, 8, 5},                                  // more levels than 8 -> 1 has
        {TextureFormat::BC1, 4, 4, 2},                                  // a 2x2 tail
        {TextureFormat::BC2, 16, 2, 1},                                 // a 2-pixel side
        {TextureFormat::BC1, 16, 16, 1, TextureUsage::ColorTarget},     // not sampled
    };
    for (const TextureDesc& desc : refused) {
        err.clear();
        CHECK_FALSE(check_direct_upload_texture(desc, err));
        CHECK_FALSE(err.empty());
    }
}

TEST_CASE("texture store: direct uploads start once, before any texture, with a completion and a framebuffer") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    std::string err;
    {
        TextureStore store(gl, false);
        DirectUploadOptions no_framebuffer = options_for(completion);
        no_framebuffer.read_framebuffer = 0;
        CHECK_FALSE(store.enable_direct_uploads(no_framebuffer, err));
        CHECK_FALSE(store.enable_direct_uploads(DirectUploadOptions{}, err));
        REQUIRE(store.enable_direct_uploads(options_for(completion), err));
        CHECK_FALSE(store.enable_direct_uploads(options_for(completion), err));
    }
    {
        TextureStore store(gl, false);
        REQUIRE(store.create({1, {TextureFormat::BC1, 4, 4, 1}}, err));
        CHECK_FALSE(store.enable_direct_uploads(options_for(completion), err));
    }
}

TEST_CASE("texture store: a texture direct uploads cannot define is refused before its GL object") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    TextureStore store(gl, false);
    std::string err;
    REQUIRE(store.enable_direct_uploads(options_for(completion), err));
    const gl::GLuint before = next_texture;
    CHECK_FALSE(store.create({1, {TextureFormat::BC1, 4, 4, 3}}, err));
    CHECK(err == "texture 1: compressed mip levels under 4 pixels are not supported by direct uploads");
    CHECK(next_texture == before);
    // The id stays free for a texture that can be uploaded.
    err.clear();
    CHECK(store.create({1, {TextureFormat::BC1, 4, 4, 1}}, err));
    store.destroy(1);
}

TEST_CASE("texture store: direct uploads keep alpha certification and the sampler cache") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    TextureStore store(gl, false);
    std::string err;
    REQUIRE(store.enable_direct_uploads(options_for(completion), err));
    const TextureDesc desc{TextureFormat::BC1, 8, 8, 2};
    REQUIRE(store.create({1, desc}, err));
    for (uint32_t mip = 0; mip < 2; ++mip) {
        // BC1 blocks whose first colour is above the second: four opaque colours (opaque_alpha.h).
        auto pixels = std::make_shared<std::vector<uint8_t>>(texture_level_size(desc, mip), uint8_t(0));
        for (size_t block = 0; block < pixels->size(); block += 8) (*pixels)[block] = 1;
        REQUIRE(store.upload(TextureUpdate{1, mip, {0, uint32_t(pixels->size())}, pixels}, {}, err));
    }
    CHECK(completion.allocations == 2);
    CHECK(store.opaque_alpha(1));
    Sampler sampler;
    store.bind(0, 1, sampler);
    const unsigned first_bind = parameter_calls;
    store.bind(0, 1, sampler);
    CHECK(parameter_calls == first_bind);   // same sampler: no parameter calls again
    store.destroy(1);
}

TEST_CASE("texture store: the first failed upload is kept and later uploads do nothing") {
    reset();
    const gl::Functions gl = fake_gl();
    FakeCompletion completion;
    TextureStore store(gl, false);
    std::string err;
    REQUIRE(store.enable_direct_uploads(options_for(completion), err));
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 1};
    REQUIRE(store.create({3, desc}, err));
    auto pixels = std::make_shared<std::vector<uint8_t>>(texture_level_size(desc, 0), uint8_t(0));
    const TextureUpdate update{3, 0, {0, uint32_t(pixels->size())}, pixels};
    pending_error = 0x0502;
    CHECK_FALSE(store.upload(update, {}, err));
    const std::string first = err;
    CHECK(first == "texture 3 mip 0: compressed upload GL error 0x0502");
    const size_t calls = events.size();
    err.clear();
    CHECK_FALSE(store.upload(update, {}, err));
    CHECK(err == first);
    CHECK(events.size() == calls);
    CHECK_FALSE(store.opaque_alpha(3));   // the failed level never counted
}

TEST_CASE("texture store: without direct uploads the frame's bytes go straight to the driver, with no waits") {
    reset();
    const gl::Functions gl = fake_gl();
    TextureStore store(gl, false);
    std::string err;
    const TextureDesc desc{TextureFormat::BC1, 4, 4, 3};   // tails are the stock path's to handle
    REQUIRE(store.create({1, desc}, err));
    const std::vector<uint8_t> arena(texture_level_size(desc, 0), 0x11);
    REQUIRE(store.upload(TextureUpdate{1, 0, {0, uint32_t(arena.size())}, nullptr}, arena, err));
    CHECK(uploaded_from == arena.data());
    CHECK(events == std::vector<std::string>{"upload"});
}
