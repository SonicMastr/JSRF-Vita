// gpu::TextureDesc -> storage on the Vita: layout, level offsets and byte sizes, against hand-worked values. The BC1,
// BC2 9x5 offsets are those our M16 work checked independently (notes/2026-10-10-m16-gxm-mip-ownership.md).
#include <doctest.h>

#include <string>

#include "texture_formats.h"

using namespace jet2gxm;

namespace {
gpu::TextureDesc desc(UINT width, UINT height, UINT levels, gpu::Format format = gpu::FORMAT_BGRA8) {
    gpu::TextureDesc d;
    d.width = width;
    d.height = height;
    d.levels = levels;
    d.format = format;
    return d;
}
TexturePlan plan(const gpu::TextureDesc& d) {
    TexturePlan out;
    std::string err;
    REQUIRE_MESSAGE(plan_texture(d, out, err), err);
    return out;
}
std::string refused(const gpu::TextureDesc& d) {
    TexturePlan out;
    std::string err;
    REQUIRE_FALSE(plan_texture(d, out, err));
    return err;
}
}  // namespace

TEST_CASE("a full chain of a power-of-two BGRA8 texture is swizzled and packed") {
    const TexturePlan p = plan(desc(64, 32, 7));
    CHECK(p.texel == TexelFormat::Bgra8);
    CHECK(p.shape == TextureShape::Swizzled);
    CHECK(p.levels == 7);
    CHECK(p.supplied_levels == 7);
    CHECK(p.faces == 1);
    CHECK(p.stride_bytes == 0);
    const uint32_t offsets[7] = {0, 8192, 10240, 10752, 10880, 10912, 10920};
    const uint32_t bytes[7] = {8192, 2048, 512, 128, 32, 8, 4};
    for (int i = 0; i < 7; ++i) {
        CHECK(p.level[i].offset == offsets[i]);
        CHECK(p.level[i].bytes == bytes[i]);
    }
    CHECK(p.level[6].width == 1);
    CHECK(p.level[6].height == 1);
    CHECK(p.bytes == 10928);   // 10924 rounded to the 16-byte texture alignment
}

TEST_CASE("a 1xN texture keeps every level one texel wide") {
    const TexturePlan p = plan(desc(1, 8, 4));
    CHECK(p.level[0].bytes == 32);
    CHECK(p.level[1].offset == 32);
    CHECK(p.level[2].offset == 48);
    CHECK(p.level[3].offset == 56);
    CHECK(p.level[3].height == 1);
    CHECK(p.bytes == 64);
}

TEST_CASE("BC1 levels stop at one block, on the enclosing power-of-two size") {
    const TexturePlan p = plan(desc(8, 4, 4, gpu::FORMAT_BC1));
    CHECK(p.texel == TexelFormat::Ubc1);
    CHECK(p.shape == TextureShape::Swizzled);
    CHECK(p.level[0].bytes == 16);   // 2x1 blocks
    CHECK(p.level[1].offset == 16);
    CHECK(p.level[1].bytes == 8);
    CHECK(p.level[3].offset == 32);
    CHECK(p.bytes == 48);   // 40 rounded to 16
}

TEST_CASE("BC1 and BC2 9x5 mip offsets match the independently checked ones") {
    // A logical 9x5 BC texture is stored padded to 16x8 (Graphics guide 6.4: BC is padded to powers of two).
    gpu::TextureDesc d = desc(16, 8, 4, gpu::FORMAT_BC1);
    TexturePlan p = plan(d);
    const uint32_t offsets[4] = {0, 64, 80, 88};
    for (int i = 0; i < 4; ++i) CHECK(p.level[i].offset == offsets[i]);
    CHECK(p.bytes == 96);

    d.format = gpu::FORMAT_BC2;
    p = plan(d);
    CHECK(p.texel == TexelFormat::Ubc2);
    const uint32_t wide[4] = {0, 128, 160, 176};
    for (int i = 0; i < 4; ++i) CHECK(p.level[i].offset == wide[i]);
    CHECK(p.bytes == 192);

    d.format = gpu::FORMAT_BC3;
    CHECK(plan(d).texel == TexelFormat::Ubc3);
    CHECK(plan(d).bytes == 192);
}

TEST_CASE("the logical size and level count of a BC level are kept for the data") {
    const TexturePlan p = plan(desc(16, 8, 5, gpu::FORMAT_BC1));
    CHECK(p.level[4].width == 1);
    CHECK(p.level[4].height == 1);
    CHECK(p.level[4].storage_width == 4);
    CHECK(p.level[4].storage_height == 4);
}

TEST_CASE("a non-power-of-two BGRA8 texture is linear with a stride of eight texels, one level") {
    TexturePlan p = plan(desc(100, 60, 1));
    CHECK(p.shape == TextureShape::Linear);
    CHECK(p.stride_bytes == 416);   // 104 texels
    CHECK(p.bytes == 24960);
    CHECK(p.level.size() == 1);

    p = plan(desc(640, 480, 1));
    CHECK(p.stride_bytes == 2560);
    CHECK(p.bytes == 1228800);

    p = plan(desc(5, 1, 3));
    CHECK(p.levels == 1);
    CHECK(p.supplied_levels == 3);
    CHECK(p.bytes == 32);
    CHECK_FALSE(p.note.empty());
}

TEST_CASE("generateMips makes the full chain from one supplied level") {
    gpu::TextureDesc d = desc(256, 128, 1);
    d.generateMips = true;
    const TexturePlan p = plan(d);
    CHECK(p.generate_mips);
    CHECK(p.levels == 9);
    CHECK(p.supplied_levels == 1);
    CHECK(p.level.size() == 9);
    d.levels = 0;   // gpu.h: levels is ignored with generateMips
    CHECK(plan(d).levels == 9);
}

TEST_CASE("generateMips of a non-power-of-two or a compressed texture keeps one level and says so") {
    gpu::TextureDesc d = desc(300, 200, 1);
    d.generateMips = true;
    TexturePlan p = plan(d);
    CHECK_FALSE(p.generate_mips);
    CHECK(p.levels == 1);
    CHECK_FALSE(p.note.empty());

    d = desc(64, 64, 1, gpu::FORMAT_BC1);
    d.generateMips = true;
    p = plan(d);
    CHECK_FALSE(p.generate_mips);
    CHECK(p.levels == 1);
    CHECK_FALSE(p.note.empty());
}

TEST_CASE("more levels than the chain has are clamped") {
    const TexturePlan p = plan(desc(8, 8, 20));
    CHECK(p.levels == 4);
    CHECK(p.supplied_levels == 20);   // the data array still has 20 entries per face
}

TEST_CASE("a volume texture is stored as its first slice") {
    gpu::TextureDesc d = desc(32, 32, 2);
    d.depth = 16;
    d.kind = gpu::KIND_3D;
    const TexturePlan p = plan(d);
    CHECK(p.shape == TextureShape::Swizzled);
    CHECK(p.faces == 1);
    CHECK(p.levels == 2);
    CHECK_FALSE(p.note.empty());
}

TEST_CASE("a cube texture stores level 0 of its six faces in a row") {
    gpu::TextureDesc d = desc(16, 16, 5);
    d.kind = gpu::KIND_CUBE;
    const TexturePlan p = plan(d);
    CHECK(p.shape == TextureShape::Cube);
    CHECK(p.faces == 6);
    CHECK(p.levels == 1);
    CHECK(p.supplied_levels == 5);
    CHECK(p.face_bytes == 1024);
    CHECK(p.bytes == 6144);
}

TEST_CASE("what the Vita cannot store is refused with a reason") {
    CHECK(refused(desc(64, 64, 1, gpu::FORMAT_FLOAT16)).find("HDR") != std::string::npos);
    CHECK(refused(desc(64, 64, 1, gpu::FORMAT_HDR10)).find("HDR") != std::string::npos);
    CHECK_FALSE(refused(desc(64, 64, 1, gpu::FORMAT_DEPTH)).empty());
    CHECK_FALSE(refused(desc(0, 64, 1)).empty());
    CHECK_FALSE(refused(desc(8192, 4, 1)).empty());
    CHECK_FALSE(refused(desc(12, 8, 1, gpu::FORMAT_BC1)).empty());   // a compressed size that is not a power of two
    gpu::TextureDesc target = desc(64, 64, 1);
    target.target = true;
    CHECK_FALSE(refused(target).empty());   // targets.h stores those
    gpu::TextureDesc cube = desc(16, 8, 1);
    cube.kind = gpu::KIND_CUBE;
    CHECK_FALSE(refused(cube).empty());
}
