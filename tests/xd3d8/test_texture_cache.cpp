// The texture side table (spec M3b-D6, §4.3 Textures, §4.6): created at CreateTexture (or at the first bind of a
// texture made otherwise), uploaded at the first bind and again after a Lock, destroyed with the resource; formats
// converted for rhi or replaced by magenta.
#include <doctest/doctest.h>
#include <xgraphics/xgraphics.h>

#include <cstring>
#include <vector>

#include "d3d_fixture.h"
#include "frame_builder.h"
#include "guest_ptr.h"
#include "resources.h"
#include "texture_cache.h"

using namespace xd3d8;

namespace {

// Writes `level` of `texture` through LockRect, as the game's upload helper does (survey §6), with byte i =
// i * 7 + seed, and returns what it wrote.
std::vector<uint8_t> fill_level(D3DTexture* texture, UINT level, uint8_t seed) {
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(gp(texture), level, g(&locked), nullptr, 0) == kS_OK);
    const uint32_t bytes = detail::level_layout(*texture, level).bytes;
    std::vector<uint8_t> data(bytes);
    for (uint32_t i = 0; i < bytes; ++i) data[i] = uint8_t(i * 7 + seed);
    std::memcpy(detail::guest_ptr<uint8_t>(locked.pBits), data.data(), bytes);
    return data;
}

const uint8_t* texture_at(const rhi::FrameList& frame, const rhi::TextureUpdate& update) {
    return frame.texture_bytes(update);
}

D3DTexture* create(UINT width, UINT height, UINT levels, DWORD format) {
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(width, height, levels, 0, format, 0, out(tex)) == kS_OK);
    return tex;
}

}  // namespace

TEST_CASE("CreateTexture records the rhi texture at once; the first bind uploads it without creating it again") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(64, 64, 2, 0x0C);
    rhi::FrameList& frame = detail::frame();
    // The create is in the frame being recorded when the game called CreateTexture: at load time, not at the title's
    // first frame (facts §10.1).
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].id == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::BC1);
    CHECK(frame.texture_creates()[0].desc.width == 64);
    CHECK(frame.texture_creates()[0].desc.height == 64);
    CHECK(frame.texture_creates()[0].desc.mip_levels == 2);
    CHECK(frame.texture_updates().empty());   // nothing written yet: uploads wait for the first bind
    REQUIRE(detail::textures().find(tex));
    CHECK(detail::textures().find(tex)->dirty);
    fill_level(tex, 0, 1);
    fill_level(tex, 1, 2);
    CHECK(detail::textures().bind(tex, frame) == 1);
    CHECK(frame.texture_creates().size() == 1);
    CHECK(frame.texture_updates().size() == 2);
}

TEST_CASE("CreateTexture of a format xd3d8 cannot convert records nothing and leaves the warning to the bind") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DTexture* dxt5 = create(16, 16, 1, 0x0F);   // DXT4/5: rhi has no BC3
    CHECK(detail::frame().texture_creates().empty());
    CHECK(detail::textures().find(dxt5) == nullptr);
    CHECK(count_log_lines_starting_with("TextureCache") == 0);
}

TEST_CASE("a texture created before the device exists is created at its first bind") {
    D3dFixture f;
    D3DTexture* tex = create(32, 32, 1, 0x0C);
    create_jsrf_device();
    rhi::FrameList& frame = detail::frame();
    CHECK(frame.texture_creates().empty());
    CHECK(detail::textures().bind(tex, frame) == 1);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].id == 1);
    CHECK(frame.texture_updates().size() == 1);
}

TEST_CASE("the first bind of a DXT1 texture uploads every level unchanged as BC1") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(64, 64, 2, 0x0C);
    const std::vector<uint8_t> level0 = fill_level(tex, 0, 1);
    const std::vector<uint8_t> level1 = fill_level(tex, 1, 2);
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    CHECK(id == 1);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].id == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::BC1);
    CHECK(frame.texture_creates()[0].desc.width == 64);
    CHECK(frame.texture_creates()[0].desc.height == 64);
    CHECK(frame.texture_creates()[0].desc.mip_levels == 2);
    REQUIRE(frame.texture_updates().size() == 2);
    // Level 0: 64x64 = 16 x 16 blocks of 8 bytes = 2048 bytes. Level 1: 32x32 = 8 x 8 blocks = 512 bytes.
    const auto& u0 = frame.texture_updates()[0];
    const auto& u1 = frame.texture_updates()[1];
    CHECK(u0.id == 1);
    CHECK(u0.mip == 0);
    REQUIRE(u0.data.size == 2048);
    CHECK(std::memcmp(texture_at(frame, u0), level0.data(), 2048) == 0);
    CHECK(u1.mip == 1);
    REQUIRE(u1.data.size == 512);
    CHECK(std::memcmp(texture_at(frame, u1), level1.data(), 512) == 0);
    // A second bind of an unchanged texture records nothing.
    CHECK(detail::textures().bind(tex, frame) == id);
    CHECK(frame.texture_creates().size() == 1);
    CHECK(frame.texture_updates().size() == 2);
    REQUIRE(detail::textures().find(tex));
    CHECK_FALSE(detail::textures().find(tex)->dirty);
    // The texture commands make a valid frame.
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

TEST_CASE("DXT2/3 goes up as BC2 blocks") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(32, 32, 1, 0x0E);
    const std::vector<uint8_t> level0 = fill_level(tex, 0, 3);
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::BC2);
    REQUIRE(frame.texture_updates().size() == 1);
    // 32x32 = 8 x 8 blocks of 16 bytes = 1024 bytes.
    REQUIRE(frame.texture_updates()[0].data.size == 1024);
    CHECK(std::memcmp(texture_at(frame, frame.texture_updates()[0]), level0.data(), 1024) == 0);
}

TEST_CASE("a LockRect after the first bind makes the next bind upload every level again") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(64, 64, 2, 0x0C);
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_updates().size() == 2);
    const std::vector<uint8_t> changed = fill_level(tex, 1, 9);   // LockRect marks the texture dirty
    CHECK(detail::textures().find(tex)->dirty);
    CHECK(detail::textures().bind(tex, frame) == 1);
    CHECK(frame.texture_creates().size() == 1);                 // same id, no new texture
    REQUIRE(frame.texture_updates().size() == 4);               // both levels again
    CHECK(frame.texture_updates()[3].mip == 1);
    CHECK(std::memcmp(texture_at(frame, frame.texture_updates()[3]), changed.data(), 512) == 0);
    // A lock of one of its surface levels writes the same memory, so it marks the texture dirty too.
    D3DSurface* level = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(tex), 0, out(level)) == kS_OK);
    CHECK_FALSE(detail::textures().find(tex)->dirty);
    D3DLOCKED_RECT locked{};
    D3DSurface_LockRect(gp(level), g(&locked), nullptr, 0);
    CHECK(detail::textures().find(tex)->dirty);
    D3DResource_Release(resource(level));
}

TEST_CASE("swizzled A8R8G8B8 is unswizzled and expanded to RGBA8") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(4, 4, 1, 0x06);
    // Texel k of the swizzled memory holds B = k, G = k + 16, R = k + 32, A = k + 64.
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(gp(tex), 0, g(&locked), nullptr, 0) == kS_OK);
    uint8_t* p = detail::guest_ptr<uint8_t>(locked.pBits);
    for (uint8_t k = 0; k < 16; ++k) {
        p[4 * k + 0] = k;
        p[4 * k + 1] = uint8_t(k + 16);
        p[4 * k + 2] = uint8_t(k + 32);
        p[4 * k + 3] = uint8_t(k + 64);
    }
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::RGBA8);
    CHECK(frame.texture_creates()[0].desc.mip_levels == 1);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 64);   // 16 texels x 4 bytes
    const uint8_t* rgba = texture_at(frame, frame.texture_updates()[0]);
    // Linear texel (x, y) is swizzled texel k = swizzle_offset(x, y, 4, 4) (Task 4's 4x4 table), as R, G, B, A.
    auto check_texel = [rgba](uint32_t x, uint32_t y, uint8_t k) {
        const uint8_t* t = rgba + (y * 4 + x) * 4;
        CHECK(t[0] == k + 32);
        CHECK(t[1] == k + 16);
        CHECK(t[2] == k);
        CHECK(t[3] == k + 64);
    };
    check_texel(1, 0, 1);
    check_texel(0, 1, 2);
    check_texel(2, 1, 6);
    check_texel(3, 3, 15);
    for (uint32_t y = 0; y < 4; ++y)
        for (uint32_t x = 0; x < 4; ++x) check_texel(x, y, uint8_t(xgraphics::swizzle_offset(x, y, 4, 4)));
}

TEST_CASE("swizzled X8R8G8B8 is unswizzled with its X byte replaced by an opaque alpha") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(2, 2, 1, 0x07);
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(gp(tex), 0, g(&locked), nullptr, 0) == kS_OK);
    uint8_t* p = detail::guest_ptr<uint8_t>(locked.pBits);
    // 2x2 Morton: (1, 0) is texel 1, (0, 1) is texel 2. Texel k holds B = k, G = k + 16, R = k + 32, X = 0.
    for (uint8_t k = 0; k < 4; ++k) {
        p[4 * k + 0] = k;
        p[4 * k + 1] = uint8_t(k + 16);
        p[4 * k + 2] = uint8_t(k + 32);
        p[4 * k + 3] = 0;
    }
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::RGBA8);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 16);
    const uint8_t* rgba = texture_at(frame, frame.texture_updates()[0]);
    const uint8_t want_10[4] = {33, 17, 1, 255};   // linear texel 1 = (1, 0) = swizzled texel 1
    const uint8_t want_01[4] = {34, 18, 2, 255};   // linear texel 2 = (0, 1) = swizzled texel 2
    CHECK(std::memcmp(rgba + 4, want_10, 4) == 0);
    CHECK(std::memcmp(rgba + 8, want_01, 4) == 0);
}

TEST_CASE("swizzled X1R5G5B5 of a non-square size is unswizzled and expanded to RGBA8") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(8, 2, 1, 0x03);
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(gp(tex), 0, g(&locked), nullptr, 0) == kS_OK);
    auto* p = detail::guest_ptr<uint16_t>(locked.pBits);
    std::memset(p, 0, 32);
    // 8x2 Morton (Task 4): (7, 1) is texel 15, (4, 0) is texel 8.
    p[15] = 0x7C00;   // red
    p[8] = 0x001F;    // blue
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 64);   // 16 texels x 4 bytes
    const uint8_t* rgba = texture_at(frame, frame.texture_updates()[0]);
    const uint8_t* red = rgba + (1 * 8 + 7) * 4;
    const uint8_t* blue = rgba + (0 * 8 + 4) * 4;
    const uint8_t* black = rgba;
    CHECK((red[0] == 255 && red[1] == 0 && red[2] == 0 && red[3] == 255));
    CHECK((blue[0] == 0 && blue[1] == 0 && blue[2] == 255 && blue[3] == 255));
    CHECK((black[0] == 0 && black[1] == 0 && black[2] == 0 && black[3] == 255));
}

TEST_CASE("swizzled A4R4G4B4, bound in Dogenzaka's cutscenes, is unswizzled and expanded to RGBA8 with its alpha") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(2, 2, 1, 0x04);
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(gp(tex), 0, g(&locked), nullptr, 0) == kS_OK);
    auto* p = detail::guest_ptr<uint16_t>(locked.pBits);
    // 2x2 Morton: (1, 0) is texel 1, (0, 1) is texel 2. A4R4G4B4: bits 15-12 A, 11-8 R, 7-4 G, 3-0 B.
    p[0] = 0x0000;
    p[1] = 0x8F00;   // half-transparent red: A = 8 -> 136
    p[2] = 0xF0F1;   // opaque green with B = 1 -> 17
    p[3] = 0xFFFF;
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    CHECK(id != 0);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::RGBA8);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 16);
    const uint8_t* rgba = texture_at(frame, frame.texture_updates()[0]);
    const uint8_t want_10[4] = {255, 0, 0, 136};
    const uint8_t want_01[4] = {0, 255, 17, 255};
    const uint8_t want_11[4] = {255, 255, 255, 255};
    CHECK(std::memcmp(rgba + 4, want_10, 4) == 0);
    CHECK(std::memcmp(rgba + 8, want_01, 4) == 0);
    CHECK(std::memcmp(rgba + 12, want_11, 4) == 0);
}

TEST_CASE("a format xd3d8 cannot convert binds one shared opaque magenta texture and warns once per format") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DTexture* dxt5 = create(16, 16, 1, 0x0F);       // DXT4/5: rhi has no BC3
    D3DTexture* p8 = create(16, 16, 1, 0x0B);         // P8: no palette support
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId magenta = detail::textures().bind(dxt5, frame);
    CHECK(magenta != 0);
    CHECK(detail::textures().bind(dxt5, frame) == magenta);
    CHECK(detail::textures().bind(p8, frame) == magenta);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::RGBA8);
    CHECK(frame.texture_creates()[0].desc.width == 1);
    CHECK(frame.texture_creates()[0].desc.height == 1);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 4);
    const uint8_t* texel = texture_at(frame, frame.texture_updates()[0]);
    CHECK((texel[0] == 255 && texel[1] == 0 && texel[2] == 255 && texel[3] == 255));
    CHECK(detail::textures().find(dxt5) == nullptr);   // no entry: nothing to destroy for it later
    CHECK(count_log_lines_starting_with("TextureCache format") == 2);
}

TEST_CASE("releasing a bound texture records destroy_texture; ids are not reused") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(32, 32, 1, 0x0C);
    D3DTexture* never_bound = create(32, 32, 1, 0x0C);   // created at CreateTexture all the same
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    CHECK(D3DResource_Release(resource(tex)) == 0);         // the last reference: destroyed
    REQUIRE(frame.texture_destroys().size() == 1);
    CHECK(frame.texture_destroys()[0] == id);
    D3DResource_Release(resource(never_bound));             // never bound, but its rhi texture exists: destroyed too
    REQUIRE(frame.texture_destroys().size() == 2);
    CHECK(frame.texture_destroys()[1] == id + 1);
    D3DTexture* next = create(32, 32, 1, 0x0C);
    CHECK(detail::textures().bind(next, frame) == id + 2);
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());      // a create and a destroy of the same id in one frame are valid
}

TEST_CASE("a texture released while SetTexture holds it is destroyed when the stage lets it go") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(32, 32, 1, 0x0C);
    D3DDevice_SetTexture(0, gp(tex));
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    D3DResource_Release(resource(tex));                     // D3D's internal reference keeps it alive
    CHECK(frame.texture_destroys().empty());
    D3DDevice_SetTexture(0, nullptr);             // drop_internal_ref -> destroy_resource
    REQUIRE(frame.texture_destroys().size() == 1);
    CHECK(frame.texture_destroys()[0] == id);
    CHECK(detail::textures().find(tex) == nullptr);
}

// Spec M18-D4.1, D4.2: the texture bookkeeping is the front's, and its commands reach the frame as texture packets
// whose levels the front converted into buffers of their own. A draw's binds go through the recorder, in stage order,
// before the draw: a create at CreateTexture, an upload at the first bind and again after a Lock, a destroy at Release.
TEST_CASE("M18-D4.2: draws upload through the recorder: a create at CreateTexture, uploads at the first bind and after a Lock") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(8, 8, 1, 0x06);   // swizzled A8R8G8B8
    const std::vector<uint8_t> first = fill_level(tex, 0, 1);
    // An XYZRHW triangle that samples stage 0's texture.
    const float vertices[3][6] = {{0, 0, 0.5f, 1, 0, 0}, {8, 0, 0.5f, 1, 1, 0}, {0, 8, 0.5f, 1, 0, 1}};
    D3DDevice_SetVertexShader(0x104);   // XYZRHW | TEX1
    f.set_stage_state(0, 12, 2);        // COLOROP SELECTARG1
    f.set_stage_state(0, 14, 2);        // COLORARG1 TEXTURE
    f.set_stage_state(0, 16, 2);        // ALPHAOP SELECTARG1
    f.set_stage_state(0, 18, 2);        // ALPHAARG1 TEXTURE
    D3DDevice_SetTexture(0, gp(tex));
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(vertices), sizeof vertices[0]);
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(vertices), sizeof vertices[0]);   // clean: no upload
    fill_level(tex, 0, 9);                                                      // a Lock: dirty again
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(vertices), sizeof vertices[0]);
    D3DDevice_SetTexture(0, nullptr);
    D3DResource_Release(resource(tex));   // destroyed: its rhi texture goes
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    using C = rhi::Command;
    const std::vector<C> expected = {C::BeginFrame, C::BeginPass, C::CreateTexture, C::UpdateTexture, C::Draw, C::Draw,
                                     C::UpdateTexture, C::Draw, C::DestroyTexture, C::EndPass, C::Present};
    CHECK(frame.commands() == expected);
    REQUIRE(frame.texture_updates().size() == 2);
    for (const rhi::TextureUpdate& u : frame.texture_updates()) {
        CHECK(u.id == 1);
        CHECK(u.mip == 0);
        REQUIRE(bool(u.pixels));   // a buffer of its own, which the frame shares
        CHECK(u.data.offset == 0);
        CHECK(u.data.size == 8 * 8 * 4);
    }
    // The two uploads are each Lock's bytes, unswizzled and expanded: they differ.
    CHECK(std::memcmp(texture_at(frame, frame.texture_updates()[0]), texture_at(frame, frame.texture_updates()[1]),
                      8 * 8 * 4) != 0);
    CHECK(frame.texture_destroys() == std::vector<rhi::TextureId>{1});
    CHECK(rhi::validate(frame).empty());
}

TEST_CASE("M24-D4: a bound texture whose header gains a linear Size is refused as magenta, though its entry stays") {
    // The bind's fast path (a clean entry, the same Format) holds only for a swizzled header (Size 0): that is the one
    // the entry was made for, and refusal_for depends on Format and Size alone.
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(64, 64, 1, 0x0C);
    fill_level(tex, 0, 1);
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    REQUIRE(id != 0);
    CHECK(detail::textures().bind(tex, frame) == id);   // clean, same header: the entry's id, no new upload
    CHECK(frame.texture_updates().size() == 1);
    tex->Size = 0x0013F03F;   // a linear 64x320 layout written over the header
    const rhi::TextureId refused = detail::textures().bind(tex, frame);
    CHECK(refused != id);
    CHECK(detail::textures().find(tex) != nullptr);
    tex->Size = 0;
    CHECK(detail::textures().bind(tex, frame) == id);
}
