// Texture storage lifetime: creation in the arena, staging the caller's data for a worker, release only after both the
// worker and the GPU are done.
#include <doctest.h>

#include <string>
#include <vector>

#include "fake_memory.h"
#include "textures.h"

using namespace jet2gxm;
using jet2gxm::test::FakeMemory;

namespace {
struct Fixture {
    FakeMemory memory;
    GpuArena arena;
    TextureStore store;
    std::string err;
    Fixture() : arena(memory, spec()), store(arena) { REQUIRE(arena.init(err)); }
    static ArenaSpec spec() {
        ArenaSpec s;
        s.name = "textures";
        s.primary_bytes = 256u << 10;
        s.granule = 64;
        return s;
    }
    StoredTexture* create(uint32_t width, uint32_t height) {
        gpu::TextureDesc d;
        d.width = width;
        d.height = height;
        StoredTexture* texture = store.create(d, err);
        REQUIRE_MESSAGE(texture != nullptr, err);
        return texture;
    }
};
}  // namespace

TEST_CASE("a texture takes its plan's bytes from the arena") {
    Fixture f;
    StoredTexture* texture = f.create(64, 64);
    CHECK(texture->plan.bytes == 16384);
    CHECK(texture->memory.bytes == 16384);
    CHECK(texture->data() == texture->memory.data);
    CHECK(f.store.live_count() == 1);
}

TEST_CASE("a texture released before any draw used it is freed once converted") {
    Fixture f;
    StoredTexture* texture = f.create(64, 64);
    f.store.release(texture);
    CHECK(f.arena.stats().live_bytes == 16384);   // the worker may still be writing it
    CHECK(f.store.live_count() == 1);
    f.store.mark_converted(texture);
    f.store.retire(0);
    CHECK(f.arena.stats().live_bytes == 0);
    CHECK(f.store.live_count() == 0);
}

TEST_CASE("a used texture is freed only when the GPU has finished its last frame") {
    Fixture f;
    StoredTexture* texture = f.create(64, 64);
    f.store.mark_converted(texture);
    f.store.note_use(*texture, 3);
    f.store.note_use(*texture, 5);
    f.store.note_use(*texture, 4);   // an older frame does not move the last use back
    f.store.release(texture);
    f.store.retire(4);
    CHECK(f.arena.stats().live_bytes == 16384);
    f.store.retire(5);
    CHECK(f.arena.stats().live_bytes == 0);
}

TEST_CASE("a texture may be written in place only when no frame in flight reads it") {
    Fixture f;
    StoredTexture* texture = f.create(64, 64);
    CHECK(f.store.can_write(*texture, 0));
    f.store.note_use(*texture, 9);
    CHECK_FALSE(f.store.can_write(*texture, 8));
    CHECK(f.store.can_write(*texture, 9));
}

TEST_CASE("an unsupported or unfitting texture is refused and nothing is kept") {
    Fixture f;
    gpu::TextureDesc d;
    d.format = gpu::FORMAT_HDR10;
    CHECK(f.store.create(d, f.err) == nullptr);
    CHECK_FALSE(f.err.empty());
    d.format = gpu::FORMAT_BGRA8;
    d.width = d.height = 1024;   // 4 MiB does not fit 256 KiB
    CHECK(f.store.create(d, f.err) == nullptr);
    CHECK(f.store.live_count() == 0);
    CHECK(f.arena.stats().live_bytes == 0);
}

TEST_CASE("staging copies the source rows so the caller's memory can change") {
    gpu::TextureDesc d;
    d.width = 2;
    d.height = 2;
    d.levels = 2;
    TexturePlan plan;
    std::string err;
    REQUIRE(plan_texture(d, plan, err));
    std::vector<uint32_t> level0 = {1, 2, 99, 3, 4, 99};   // pitch of 3 pixels
    std::vector<uint32_t> level1 = {5};
    const gpu::SubData initial[2] = {{level0.data(), 12, 0}, {level1.data(), 4, 0}};
    Staging staging;
    REQUIRE(stage_source(plan, initial, staging, err));
    level0[0] = 1000;
    level1[0] = 1000;
    REQUIRE(staging.data.size() == 2);
    CHECK(staging.data[0].rowPitch == 8);
    const uint32_t* top = static_cast<const uint32_t*>(staging.data[0].data);
    CHECK(std::vector<uint32_t>(top, top + 4) == std::vector<uint32_t>{1, 2, 3, 4});
    CHECK(*static_cast<const uint32_t*>(staging.data[1].data) == 5);
}

TEST_CASE("staging keeps one entry per subresource of the desc and skips the levels the plan drops") {
    gpu::TextureDesc d;
    d.width = 3;
    d.height = 2;
    d.levels = 2;
    TexturePlan plan;
    std::string err;
    REQUIRE(plan_texture(d, plan, err));
    const std::vector<uint32_t> level0(6, 7);
    const gpu::SubData initial[2] = {{level0.data(), 12, 0}, {nullptr, 0, 0}};
    Staging staging;
    REQUIRE(stage_source(plan, initial, staging, err));
    REQUIRE(staging.data.size() == 2);
    CHECK(staging.data[1].data == nullptr);
    CHECK(staging.bytes.size() == 24);
}

TEST_CASE("staging copies compressed rows of blocks, and no data stays no data") {
    gpu::TextureDesc d;
    d.width = 8;
    d.height = 8;
    d.format = gpu::FORMAT_BC1;
    TexturePlan plan;
    std::string err;
    REQUIRE(plan_texture(d, plan, err));
    const std::vector<uint8_t> blocks(64, 3);   // two rows of blocks with a padded pitch of 32
    const gpu::SubData initial = {blocks.data(), 32, 0};
    Staging staging;
    REQUIRE(stage_source(plan, &initial, staging, err));
    CHECK(staging.data[0].rowPitch == 16);
    CHECK(staging.bytes.size() == 32);
    REQUIRE(stage_source(plan, nullptr, staging, err));
    CHECK(staging.data.empty());
}

TEST_CASE("a staged image converts to the same bytes as the source") {
    gpu::TextureDesc d;
    d.width = 16;
    d.height = 8;
    d.generateMips = true;
    TexturePlan plan;
    std::string err;
    REQUIRE(plan_texture(d, plan, err));
    std::vector<uint32_t> pixels(16 * 8);
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = uint32_t(i * 0x01020304u);
    const gpu::SubData initial = {pixels.data(), 64, 0};
    Staging staging;
    REQUIRE(stage_source(plan, &initial, staging, err));
    ConvertScratch scratch;
    std::vector<uint8_t> direct(plan.bytes, 1), staged(plan.bytes, 2);
    REQUIRE(convert_image(plan, &initial, direct.data(), scratch, err));
    REQUIRE(convert_image(plan, staging.data.data(), staged.data(), scratch, err));
    CHECK(direct == staged);
}
