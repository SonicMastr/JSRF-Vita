// M17 Task 28: the native GXM renderer's texture arena (spec M17-D7, D3). Portable code: the allocator, the id map,
// copy-on-write revisions and notification retirement run on a fake memory span and a scripted notification word.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "gxm/m17/slot_ring.h"
#include "gxm/m17/texture_arena.h"
#include "gxm/m17/texture_layout.h"

namespace {
namespace m17 = rhi::gxm::m17;
using rhi::TextureDesc;
using rhi::TextureFormat;
using rhi::TextureUsage;

// The notification word, scripted. wait() records the serial; with `complete_on_wait` it also lets the word reach it,
// as sceGxmNotificationWait returning means the scene is done.
struct FakeNotifications : m17::NotificationSource {
    uint32_t word = 0;
    bool complete_on_wait = true;
    std::vector<uint32_t> waits;
    uint32_t current() const override { return word; }
    bool wait(uint32_t serial) override {
        waits.push_back(serial);
        if (complete_on_wait) word = serial;
        return true;
    }
};

// A small arena (granule 64) over an ordinary buffer. Memory starts as 0xAA so a missing zero-fill shows.
struct Fixture {
    explicit Fixture(uint32_t bytes = 64 * 1024) : memory(bytes, 0xAA), arena(memory.data(), bytes, notes) {}
    std::vector<uint8_t> memory;
    FakeNotifications notes;
    m17::TextureArena arena;
};

TextureDesc rgba(uint32_t w, uint32_t h, uint32_t mips = 1) { return {TextureFormat::RGBA8, w, h, mips}; }
TextureDesc block(TextureFormat format, uint32_t w, uint32_t h, uint32_t mips = 1) { return {format, w, h, mips}; }

std::vector<uint8_t> solid_level(const TextureDesc& desc, uint32_t mip, uint8_t value) {
    return std::vector<uint8_t>(rhi::texture_level_size(desc, mip), value);
}

// Whether every byte of [offset, offset + bytes) of the arena's memory is `value`.
bool all_bytes(const Fixture& f, const m17::TextureRevision& rev, uint32_t offset_in_revision, uint64_t bytes, uint8_t value) {
    const uint8_t* p = f.memory.data() + rev.offset + offset_in_revision;
    return std::all_of(p, p + bytes, [value](uint8_t b) { return b == value; });
}

uint32_t round_up(uint64_t bytes, uint32_t granule) { return uint32_t((bytes + granule - 1) / granule * granule); }
}  // namespace

TEST_CASE("allocation sizes equal the swizzled texture bytes rounded to the granule") {
    Fixture f;
    const std::vector<TextureDesc> descs = {
        rgba(64, 64, 7),                     // a full chain
        rgba(1, 1),                          // 4 bytes still take a granule
        rgba(32, 8, 6),                      // a chain whose short side runs out first
        block(TextureFormat::BC1, 16, 16, 3),
        block(TextureFormat::BC2, 8, 8, 2),
        block(TextureFormat::BC1, 2, 2),     // smaller than one 4x4 block
        block(TextureFormat::BC2, 128, 32, 8),
    };
    rhi::TextureId id = 1;
    uint32_t previous_end = 0;
    for (const TextureDesc& desc : descs) {
        std::string err;
        REQUIRE_MESSAGE(f.arena.create(id, desc, err), err);
        const auto rev = f.arena.revision(id);
        REQUIRE(rev);
        const uint64_t exact = m17::swizzled_texture_bytes(desc);
        CHECK(rev->bytes == round_up(exact, m17::kTextureGranule));
        CHECK(rev->bytes == f.arena.allocation_bytes(desc));
        CHECK(rev->bytes >= exact);
        CHECK(rev->offset % m17::kTextureGranule == 0);
        CHECK(rev->offset >= previous_end);    // fresh extents come from the front, one after another
        previous_end = rev->offset + rev->bytes;
        ++id;
    }
    CHECK(f.arena.extents().total_bytes() - f.arena.extents().free_bytes() == previous_end);
    CHECK(f.arena.stats().images == descs.size());
}

TEST_CASE("a non-power-of-two Sampled texture is refused with its size named") {
    Fixture f;
    std::string err;
    CHECK_FALSE(f.arena.create(7, rgba(100, 64), err));
    CHECK(err.find("100x64") != std::string::npos);
    CHECK(err.find("texture 7") != std::string::npos);
    CHECK(err.find("power") != std::string::npos);
    CHECK_FALSE(f.arena.create(8, rgba(64, 48, 3), err));
    CHECK(err.find("64x48") != std::string::npos);
    CHECK_FALSE(f.arena.create(9, block(TextureFormat::BC1, 12, 12), err));
    CHECK(err.find("12x12") != std::string::npos);
    // Nothing was reserved and the ids stay free.
    CHECK(f.arena.extents().free_bytes() == f.arena.extents().total_bytes());
    CHECK_FALSE(f.arena.revision(7));
    CHECK(f.arena.create(7, rgba(64, 64), err));

    // The other things the arena refuses, each naming the texture.
    CHECK_FALSE(f.arena.create(20, rgba(0, 4), err));
    CHECK_FALSE(f.arena.create(21, rgba(8192, 4), err));
    CHECK_FALSE(f.arena.create(22, rgba(16, 16, 6), err));    // 16x16 has five levels
    CHECK(err.find("texture 22") != std::string::npos);
    CHECK_FALSE(f.arena.create(23, {TextureFormat::RGBA8, 64, 64, 1, TextureUsage::ColorTarget}, err));
    CHECK_FALSE(f.arena.create(24, {TextureFormat::D24S8, 64, 64, 1, TextureUsage::DepthTarget}, err));
    CHECK_FALSE(f.arena.create(7, rgba(8, 8), err));          // already exists
    CHECK(err.find("texture 7") != std::string::npos);
}

TEST_CASE("swizzled uploads equal the texture_layout copies") {
    Fixture f;
    std::string err;
    // RGBA8: every pixel distinct, so a wrong Morton order shows.
    const TextureDesc small = rgba(8, 4);
    std::vector<uint8_t> pixels(8 * 4 * 4);
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = uint8_t(i * 7 + 1);
    REQUIRE(f.arena.create(1, small, err));
    REQUIRE(f.arena.update(1, 0, pixels.data(), pixels.size(), err));
    std::vector<uint8_t> expected(pixels.size());
    m17::morton_copy_rgba8(pixels.data(), 8, 4, expected.data());
    const auto rev = *f.arena.revision(1);
    CHECK(std::equal(expected.begin(), expected.end(), f.memory.begin() + rev.offset));

    // BC2: the block reorder and the endpoint normalization.
    const TextureDesc bc2 = block(TextureFormat::BC2, 8, 8);
    std::vector<uint8_t> blocks(4 * 16);
    for (size_t i = 0; i < blocks.size(); ++i) blocks[i] = uint8_t(i * 13 + 5);
    REQUIRE(f.arena.create(2, bc2, err));
    REQUIRE(f.arena.update(2, 0, blocks.data(), blocks.size(), err));
    std::vector<uint8_t> expected_blocks(blocks.size());
    m17::reorder_bc(TextureFormat::BC2, blocks.data(), 8, 8, 8, 8, expected_blocks.data());
    const auto bc_rev = *f.arena.revision(2);
    CHECK(std::equal(expected_blocks.begin(), expected_blocks.end(), f.memory.begin() + bc_rev.offset));
    CHECK(f.arena.stats().uploaded_bytes == pixels.size() + blocks.size());

    // A wrong level size or level number is refused and writes nothing.
    CHECK_FALSE(f.arena.update(1, 0, pixels.data(), pixels.size() - 4, err));
    CHECK_FALSE(f.arena.update(1, 1, pixels.data(), pixels.size(), err));
    CHECK_FALSE(f.arena.update(99, 0, pixels.data(), pixels.size(), err));
    CHECK(err.find("texture 99") != std::string::npos);
}

TEST_CASE("update of an in-flight texture creates a new revision and retires the old one by notification") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(4, 4);
    REQUIRE(f.arena.create(1, desc, err));
    const auto first = solid_level(desc, 0, 0x11);
    REQUIRE(f.arena.update(1, 0, first.data(), first.size(), err));
    const auto old_rev = *f.arena.note_use(1, /*scene serial*/ 5);    // a scene that will sample it
    f.arena.note_submitted(5);
    f.notes.word = 3;                                                   // the GPU is at scene 3: scene 5 pending
    CHECK(all_bytes(f, old_rev, 0, 64, 0x11));

    const auto second = solid_level(desc, 0, 0x22);
    REQUIRE(f.arena.update(1, 0, second.data(), second.size(), err));
    const auto new_rev = *f.arena.revision(1);
    CHECK(new_rev.offset != old_rev.offset);
    CHECK(new_rev.number != old_rev.number);
    CHECK(all_bytes(f, new_rev, 0, 64, 0x22));
    CHECK(all_bytes(f, old_rev, 0, 64, 0x11));                // the frame in flight keeps the old texels
    CHECK(f.arena.stats().copy_on_write == 1);
    CHECK(f.arena.stats().parked_bytes == old_rev.bytes);

    // Until the notification word reaches 5 the old extent is not reusable.
    f.arena.retire();
    CHECK(f.arena.stats().parked_bytes == old_rev.bytes);
    REQUIRE(f.arena.create(2, desc, err));
    CHECK(f.arena.revision(2)->offset != old_rev.offset);
    f.notes.word = 4;
    f.arena.retire();
    CHECK(f.arena.stats().parked_bytes == old_rev.bytes);

    f.notes.word = 5;
    f.arena.retire();
    CHECK(f.arena.stats().parked_bytes == 0);
    CHECK(f.arena.stats().retired_revisions == 1);
    REQUIRE(f.arena.create(3, desc, err));                    // best fit takes the freed hole again
    CHECK(f.arena.revision(3)->offset == old_rev.offset);
    CHECK(f.notes.waits.empty());                              // retirement never needed a wait
}

TEST_CASE("an update with no scene sampling the texture is written in place") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(4, 4);
    REQUIRE(f.arena.create(1, desc, err));
    const auto a = solid_level(desc, 0, 0x33);
    REQUIRE(f.arena.update(1, 0, a.data(), a.size(), err));
    const auto before = *f.arena.revision(1);
    const auto b = solid_level(desc, 0, 0x44);
    REQUIRE(f.arena.update(1, 0, b.data(), b.size(), err));    // never sampled: nobody reads the old texels
    CHECK(f.arena.revision(1)->offset == before.offset);
    CHECK(f.arena.revision(1)->number == before.number);
    CHECK(f.arena.stats().in_place_updates == 2);
    CHECK(f.arena.stats().copy_on_write == 0);

    // Sampled by scene 8 and the word has reached it: also in place.
    f.arena.note_use(1, 8);
    f.notes.word = 8;
    REQUIRE(f.arena.update(1, 0, a.data(), a.size(), err));
    CHECK(f.arena.revision(1)->offset == before.offset);
    CHECK(f.arena.stats().copy_on_write == 0);
}

TEST_CASE("copy on write keeps the levels it does not replace") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(8, 8, 4);     // 8x8, 4x4, 2x2, 1x1
    REQUIRE(f.arena.create(1, desc, err));
    for (uint32_t mip = 0; mip < 4; ++mip) {
        const auto level = solid_level(desc, mip, uint8_t(0x10 * (mip + 1)));
        REQUIRE(f.arena.update(1, mip, level.data(), level.size(), err));
    }
    const auto old_rev = *f.arena.note_use(1, 10);
    f.arena.note_submitted(10);
    f.notes.word = 9;
    const auto replacement = solid_level(desc, 1, 0xEE);
    REQUIRE(f.arena.update(1, 1, replacement.data(), replacement.size(), err));
    const auto new_rev = *f.arena.revision(1);
    REQUIRE(new_rev.offset != old_rev.offset);

    // Level offsets in the swizzled chain: 256, 64, 16, 4 bytes.
    CHECK(all_bytes(f, new_rev, 0, 256, 0x10));      // level 0 carried over
    CHECK(all_bytes(f, new_rev, 256, 64, 0xEE));     // level 1 replaced
    CHECK(all_bytes(f, new_rev, 320, 16, 0x30));
    CHECK(all_bytes(f, new_rev, 336, 4, 0x40));
    CHECK(all_bytes(f, old_rev, 256, 64, 0x20));     // the old revision is untouched
    CHECK(f.arena.stats().copied_bytes == 256 + 16 + 4);
}

TEST_CASE("serials compare wrap-safe in retirement") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(4, 4);
    REQUIRE(f.arena.create(1, desc, err));
    const auto a = solid_level(desc, 0, 1);
    REQUIRE(f.arena.update(1, 0, a.data(), a.size(), err));
    // The scene's serial has wrapped past 2^32: the word still reads 0xFFFFFFFE.
    const auto old_rev = *f.arena.note_use(1, 2);
    f.arena.note_submitted(2);
    f.notes.word = 0xFFFFFFFEu;
    REQUIRE(f.arena.update(1, 0, a.data(), a.size(), err));
    CHECK(f.arena.stats().copy_on_write == 1);
    CHECK(f.arena.stats().parked_bytes == old_rev.bytes);
    f.notes.word = 0xFFFFFFFFu;
    f.arena.retire();
    CHECK(f.arena.stats().parked_bytes == old_rev.bytes);   // still before serial 2
    f.notes.word = 1;
    f.arena.retire();
    CHECK(f.arena.stats().parked_bytes == old_rev.bytes);
    f.notes.word = 2;
    f.arena.retire();
    CHECK(f.arena.stats().parked_bytes == 0);

    // The new revision is sampled by scene 0xFFFFFFFE, and the word is one scene short of it.
    f.arena.note_use(1, 0xFFFFFFFEu);
    f.notes.word = 0xFFFFFFFDu;
    REQUIRE(f.arena.update(1, 0, a.data(), a.size(), err));
    CHECK(f.arena.stats().copy_on_write == 2);              // 0xFFFFFFFE is pending at 0xFFFFFFFD
}

TEST_CASE("destroying an in-flight texture parks its revision, an idle one frees it") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(16, 16);
    REQUIRE(f.arena.create(1, desc, err));
    REQUIRE(f.arena.create(2, desc, err));
    const uint32_t bytes = f.arena.revision(1)->bytes;
    f.arena.note_use(1, 4);
    f.arena.note_submitted(4);
    f.notes.word = 3;
    REQUIRE(f.arena.destroy(1, err));
    REQUIRE(f.arena.destroy(2, err));                       // never sampled
    CHECK(f.arena.stats().parked_bytes == bytes);
    CHECK(f.arena.extents().total_bytes() - f.arena.extents().free_bytes() == bytes);
    CHECK_FALSE(f.arena.revision(1));
    CHECK_FALSE(f.arena.note_use(1, 5));
    CHECK_FALSE(f.arena.destroy(1, err));
    CHECK(err.find("texture 1") != std::string::npos);
    f.notes.word = 4;
    f.arena.retire();
    CHECK(f.arena.extents().free_bytes() == f.arena.extents().total_bytes());
}

TEST_CASE("a full arena waits for retirements, retries once, then fails with the bytes") {
    // 16 granules of 64 bytes. A 16x16 RGBA8 image is exactly 1024 bytes: it fills the arena.
    const uint32_t arena_bytes = 1024;
    const TextureDesc full = rgba(16, 16);
    std::string err;

    SUBCASE("the wait frees the parked revision and the retry succeeds") {
        Fixture f(arena_bytes);
        REQUIRE(f.arena.create(1, full, err));
        f.arena.note_use(1, 7);
        f.arena.note_submitted(7);
        f.notes.word = 6;
        REQUIRE(f.arena.destroy(1, err));                   // parked behind scene 7
        REQUIRE(f.arena.create(2, full, err));
        CHECK(f.notes.waits == std::vector<uint32_t>{7});
        CHECK(f.arena.revision(2)->offset == 0);
        CHECK(f.arena.stats().waits == 1);
        CHECK(f.arena.stats().parked_bytes == 0);
    }
    SUBCASE("the wait names the newest submitted scene, which the word cannot pass while the render thread waits") {
        // sceGxmNotificationWait completes only when *address == value (gxm/init.h, spec M17-D2): a wait for the
        // parked scene 7 after scene 9 was submitted could start after the word moved to 8 or 9 and never return.
        Fixture f(arena_bytes);
        REQUIRE(f.arena.create(1, full, err));
        f.arena.note_use(1, 7);
        f.arena.note_submitted(7);
        f.notes.word = 6;
        REQUIRE(f.arena.destroy(1, err));                   // parked behind scene 7
        f.arena.note_submitted(9);                          // two more scenes ended since
        REQUIRE(f.arena.create(2, full, err));
        CHECK(f.notes.waits == std::vector<uint32_t>{9});
        CHECK(f.arena.revision(2)->offset == 0);
    }
    SUBCASE("the notification word already past the scene needs no wait") {
        Fixture f(arena_bytes);
        REQUIRE(f.arena.create(1, full, err));
        f.arena.note_use(1, 7);
        f.arena.note_submitted(7);
        f.notes.word = 6;
        REQUIRE(f.arena.destroy(1, err));
        f.notes.word = 7;                                    // the GPU finished since
        REQUIRE(f.arena.create(2, full, err));
        CHECK(f.notes.waits.empty());
    }
    SUBCASE("a wait that frees too little fails after exactly one wait, naming the bytes") {
        Fixture f(arena_bytes);
        f.notes.complete_on_wait = false;                   // sceGxmNotificationWait returned but the word did not move
        REQUIRE(f.arena.create(1, full, err));
        f.arena.note_use(1, 7);
        f.arena.note_submitted(7);
        f.notes.word = 6;
        REQUIRE(f.arena.destroy(1, err));
        CHECK_FALSE(f.arena.create(2, full, err));
        CHECK(f.notes.waits.size() == 1);
        CHECK(err.find("1024") != std::string::npos);
        CHECK(err.find("texture arena") != std::string::npos);
        CHECK(err.find("texture 2") != std::string::npos);
        CHECK(f.arena.stats().failures == 1);
        CHECK_FALSE(f.arena.revision(2));
    }
    SUBCASE("live textures only: nothing to wait for, the error names the bytes") {
        Fixture f(arena_bytes);
        REQUIRE(f.arena.create(1, full, err));
        CHECK_FALSE(f.arena.create(2, rgba(4, 4), err));
        CHECK(f.notes.waits.empty());
        CHECK(err.find("64 bytes") != std::string::npos);
        CHECK(err.find("0 bytes free") != std::string::npos);
    }
    SUBCASE("a parked revision behind a scene that was never submitted is not waited for") {
        Fixture f(arena_bytes);
        REQUIRE(f.arena.create(1, full, err));
        f.arena.note_use(1, 9);                              // scene 9 is still being built: no EndScene yet
        f.arena.note_submitted(8);
        f.notes.word = 8;
        REQUIRE(f.arena.destroy(1, err));
        CHECK_FALSE(f.arena.create(2, full, err));
        CHECK(f.notes.waits.empty());                       // a wait for an unsubmitted scene would never return
        CHECK(err.find("1024") != std::string::npos);
    }
    SUBCASE("the wait targets the latest submitted parked scene so one wait frees them all") {
        Fixture f(arena_bytes);
        const TextureDesc half = rgba(16, 8);               // 512 bytes
        REQUIRE(f.arena.create(1, half, err));
        REQUIRE(f.arena.create(2, half, err));
        f.arena.note_use(1, 11);
        f.arena.note_use(2, 12);
        f.arena.note_submitted(12);
        f.notes.word = 10;
        REQUIRE(f.arena.destroy(1, err));
        REQUIRE(f.arena.destroy(2, err));
        REQUIRE(f.arena.create(3, full, err));              // needs both halves, merged
        CHECK(f.notes.waits == std::vector<uint32_t>{12});
    }
    SUBCASE("a copy on write that cannot place its new revision fails and changes nothing") {
        Fixture f(arena_bytes);
        REQUIRE(f.arena.create(1, full, err));
        const auto pixels = solid_level(full, 0, 0x55);
        REQUIRE(f.arena.update(1, 0, pixels.data(), pixels.size(), err));
        const bool opaque_before = f.arena.opaque_alpha(1);
        const auto rev = *f.arena.note_use(1, 3);
        f.arena.note_submitted(3);
        f.notes.word = 2;
        f.notes.complete_on_wait = false;
        std::vector<uint8_t> changed(pixels.size(), 0x00);
        CHECK_FALSE(f.arena.update(1, 0, changed.data(), changed.size(), err));
        CHECK(err.find("1024") != std::string::npos);
        CHECK(f.arena.revision(1)->number == rev.number);
        CHECK(all_bytes(f, rev, 0, 1024, 0x55));
        CHECK(f.arena.opaque_alpha(1) == opaque_before);
        CHECK(f.arena.stats().uploaded_bytes == pixels.size());   // the refused upload is not counted
    }
}

TEST_CASE("alpha levels are updated per accepted level upload") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(4, 4, 3);              // 4x4, 2x2, 1x1
    CHECK(f.arena.opaque_alpha(0));                      // unbound stages sample the opaque white texture
    CHECK_FALSE(f.arena.opaque_alpha(1));                // unknown
    REQUIRE(f.arena.create(1, desc, err));
    CHECK_FALSE(f.arena.opaque_alpha(1));                // nothing uploaded yet

    std::vector<std::vector<uint8_t>> opaque(3), clear(3);
    for (uint32_t mip = 0; mip < 3; ++mip) {
        opaque[mip].assign(rhi::texture_level_size(desc, mip), 0x80);
        for (size_t i = 3; i < opaque[mip].size(); i += 4) opaque[mip][i] = 255;
        clear[mip] = opaque[mip];
        clear[mip][3] = 0;
    }
    REQUIRE(f.arena.update(1, 0, opaque[0].data(), opaque[0].size(), err));
    REQUIRE(f.arena.update(1, 1, opaque[1].data(), opaque[1].size(), err));
    CHECK_FALSE(f.arena.opaque_alpha(1));                // level 2 is missing
    REQUIRE(f.arena.update(1, 2, opaque[2].data(), opaque[2].size(), err));
    CHECK(f.arena.opaque_alpha(1));

    REQUIRE(f.arena.update(1, 1, clear[1].data(), clear[1].size(), err));
    CHECK_FALSE(f.arena.opaque_alpha(1));                // a replacement upload clears its level's certificate
    REQUIRE(f.arena.update(1, 1, opaque[1].data(), opaque[1].size(), err));
    CHECK(f.arena.opaque_alpha(1));

    // A refused upload (wrong size) leaves the certificate alone.
    CHECK_FALSE(f.arena.update(1, 0, clear[0].data(), clear[0].size() - 4, err));
    CHECK(f.arena.opaque_alpha(1));

    // The certificate follows the texture through a copy on write.
    f.arena.note_use(1, 6);
    f.arena.note_submitted(6);
    f.notes.word = 5;
    REQUIRE(f.arena.update(1, 2, opaque[2].data(), opaque[2].size(), err));
    CHECK(f.arena.stats().copy_on_write == 1);
    CHECK(f.arena.opaque_alpha(1));
    REQUIRE(f.arena.update(1, 0, clear[0].data(), clear[0].size(), err));
    CHECK_FALSE(f.arena.opaque_alpha(1));

    REQUIRE(f.arena.destroy(1, err));
    CHECK_FALSE(f.arena.opaque_alpha(1));

    // Compressed levels use the same certificate: an opaque BC2 block is all-0xFF alpha.
    const TextureDesc bc2 = block(TextureFormat::BC2, 4, 4);
    REQUIRE(f.arena.create(2, bc2, err));
    std::vector<uint8_t> bc2_block(16, 0xFF);
    REQUIRE(f.arena.update(2, 0, bc2_block.data(), bc2_block.size(), err));
    CHECK(f.arena.opaque_alpha(2));
    bc2_block[0] = 0x00;
    REQUIRE(f.arena.update(2, 0, bc2_block.data(), bc2_block.size(), err));
    CHECK_FALSE(f.arena.opaque_alpha(2));
}

TEST_CASE("a revision's first use clears the levels nobody wrote, and only those") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(8, 8, 4);
    REQUIRE(f.arena.create(1, desc, err));
    const auto level0 = solid_level(desc, 0, 0x77);
    REQUIRE(f.arena.update(1, 0, level0.data(), level0.size(), err));
    const auto rev = *f.arena.note_use(1, 1);
    CHECK(all_bytes(f, rev, 0, 256, 0x77));
    CHECK(all_bytes(f, rev, 256, 64 + 16 + 4, 0x00));
    CHECK(f.arena.stats().zero_filled_bytes == 64 + 16 + 4);

    // A complete texture costs nothing and a second use costs nothing.
    const TextureDesc flat = rgba(4, 4);
    REQUIRE(f.arena.create(2, flat, err));
    const auto flat_pixels = solid_level(flat, 0, 0x66);
    REQUIRE(f.arena.update(2, 0, flat_pixels.data(), flat_pixels.size(), err));
    const auto before = f.arena.stats().zero_filled_bytes;
    f.arena.note_use(2, 1);
    f.arena.note_use(1, 2);
    CHECK(f.arena.stats().zero_filled_bytes == before);
}

TEST_CASE("note_use keeps the later serial and the revision is stable between updates") {
    Fixture f;
    std::string err;
    const TextureDesc desc = rgba(4, 4);
    REQUIRE(f.arena.create(1, desc, err));
    const auto pixels = solid_level(desc, 0, 9);
    REQUIRE(f.arena.update(1, 0, pixels.data(), pixels.size(), err));
    const auto first = *f.arena.note_use(1, 20);
    const auto again = *f.arena.note_use(1, 10);        // a lower serial must not shorten the revision's life
    CHECK(first.number == again.number);
    f.arena.note_submitted(20);
    f.notes.word = 15;                                   // past 10, before 20
    REQUIRE(f.arena.update(1, 0, pixels.data(), pixels.size(), err));
    CHECK(f.arena.stats().copy_on_write == 1);
}

TEST_CASE("best fit takes the smallest hole that fits and keeps the large one") {
    // Holes of 3, 5 and 2 granules between live blocks, in that address order. 64-byte granule.
    m17::ExtentAllocator alloc(64 * 64);
    std::vector<uint32_t> blocks;
    const uint32_t sizes[] = {3, 1, 5, 1, 2, 1};            // hole, wall, hole, wall, hole, wall
    uint32_t offset_of[6];
    for (int i = 0; i < 6; ++i) {
        auto offset = alloc.allocate(sizes[i] * 64);
        REQUIRE(offset);
        offset_of[i] = *offset;
    }
    REQUIRE(alloc.release(offset_of[0], 3 * 64));
    REQUIRE(alloc.release(offset_of[2], 5 * 64));
    REQUIRE(alloc.release(offset_of[4], 2 * 64));

    // First fit would have taken the 3-granule hole (lowest address). Best fit takes the exact 2.
    auto two = alloc.allocate(2 * 64);
    REQUIRE(two);
    CHECK(*two == offset_of[4]);
    // 4 granules: only the 5-hole holds it; its remainder (1 granule) stays free just after.
    auto four = alloc.allocate(4 * 64);
    REQUIRE(four);
    CHECK(*four == offset_of[2]);
    // 1 granule: the smallest hole is that 1-granule remainder (the 3-hole is bigger).
    auto one = alloc.allocate(64);
    REQUIRE(one);
    CHECK(*one == offset_of[2] + 4 * 64);
    // 3 granules: the 3-hole exactly, even though the tail of the arena is larger.
    auto three = alloc.allocate(3 * 64);
    REQUIRE(three);
    CHECK(*three == offset_of[0]);
}

TEST_CASE("equal best-fit candidates resolve to the lowest offset") {
    m17::ExtentAllocator alloc(16 * 64);
    uint32_t offsets[6];
    for (int i = 0; i < 6; ++i) offsets[i] = *alloc.allocate((i % 2 == 0 ? 2 : 1) * 64);
    REQUIRE(alloc.release(offsets[4], 2 * 64));
    REQUIRE(alloc.release(offsets[0], 2 * 64));
    CHECK(*alloc.allocate(2 * 64) == offsets[0]);
    CHECK(*alloc.allocate(2 * 64) == offsets[4]);
}

TEST_CASE("freed neighbours merge and fragmentation is reported") {
    m17::ExtentAllocator alloc(8 * 64);
    const uint32_t a = *alloc.allocate(2 * 64), b = *alloc.allocate(2 * 64), c = *alloc.allocate(2 * 64),
                   d = *alloc.allocate(2 * 64);
    CHECK(alloc.free_bytes() == 0);
    CHECK_FALSE(alloc.allocate(64));
    REQUIRE(alloc.release(a, 2 * 64));
    REQUIRE(alloc.release(c, 2 * 64));
    // 256 bytes are free, but in two separate extents: a 3-granule request fits nowhere.
    CHECK(alloc.free_bytes() == 4 * 64);
    CHECK(alloc.largest_free() == 2 * 64);
    CHECK(alloc.extent_count() == 2);
    CHECK_FALSE(alloc.allocate(3 * 64));
    // Freeing the block between them merges all three into one extent.
    REQUIRE(alloc.release(b, 2 * 64));
    CHECK(alloc.extent_count() == 1);
    CHECK(alloc.largest_free() == 6 * 64);
    REQUIRE(alloc.release(d, 2 * 64));
    CHECK(alloc.extents() == std::vector<std::pair<uint32_t, uint32_t>>{{0, 8 * 64}});
    // A double free or a free outside the range is refused and changes nothing.
    CHECK_FALSE(alloc.release(0, 64));
    CHECK_FALSE(alloc.release(7 * 64, 2 * 64));
    CHECK(alloc.free_bytes() == 8 * 64);
}

TEST_CASE("the arena reuses holes across a create-destroy churn without losing bytes") {
    Fixture f(256 * 1024);
    std::string err;
    // Create a mix, destroy every other one, create again: the free space is exactly what was freed, and every new
    // image lands in a hole when one fits.
    std::vector<rhi::TextureId> ids;
    for (rhi::TextureId id = 1; id <= 24; ++id) {
        const uint32_t side = 4u << (id % 4);           // 4, 8, 16, 32
        REQUIRE(f.arena.create(id, rgba(side, side, 2), err));
        ids.push_back(id);
    }
    const uint32_t used = f.arena.extents().total_bytes() - f.arena.extents().free_bytes();
    // Destroy the even ids below 24: five 4x4 images (128 bytes each) and six 16x16 (1280). Image 24, the last one,
    // is left alone because its extent would merge into the free tail and stop being a hole.
    uint32_t freed = 0;
    for (rhi::TextureId id : ids)
        if (id % 2 == 0 && id < 24) {
            freed += f.arena.revision(id)->bytes;
            REQUIRE(f.arena.destroy(id, err));
        }
    CHECK(f.arena.extents().total_bytes() - f.arena.extents().free_bytes() == used - freed);
    // Eleven new images that fit the holes exactly: each lands in one, inside the old high-water mark.
    for (rhi::TextureId id = 101; id <= 111; ++id) {
        const uint32_t side = id <= 105 ? 4u : 16u;
        REQUIRE(f.arena.create(id, rgba(side, side, 2), err));
        CHECK(f.arena.revision(id)->offset + f.arena.revision(id)->bytes <= used);
    }
    CHECK(f.arena.extents().total_bytes() - f.arena.extents().free_bytes() == used);
    CHECK(f.arena.stats().peak_allocated_bytes == used);
}

TEST_CASE("validate_frame runs the shared texture checks on the arena's own table") {
    Fixture f;
    std::string err;
    rhi::FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(1, rgba(4, 4));
    const std::vector<uint8_t> pixels(4 * 4 * 4, 1);
    frame.update_texture(1, 0, pixels.data(), pixels.size());
    CHECK(f.arena.validate_frame(frame, err));
    CHECK(err.empty());

    rhi::FrameList duplicate;
    duplicate.begin_frame(2);
    duplicate.create_texture(1, rgba(4, 4));
    CHECK_FALSE(f.arena.validate_frame(duplicate, err));
    CHECK(err.find("texture 1") != std::string::npos);
}
