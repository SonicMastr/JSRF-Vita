// The scans of new textures and meshes (gxm/scans.h): their results from a staging block are those from the game's own
// pointers, bit for bit, and an object that has none proves nothing (gxm/objects.h).
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "alpha.h"
#include "doctest.h"
#include "objects.h"
#include "scans.h"
#include "texture_data.h"

namespace {

using jet2::gxm::GeometryScan;
using jet2::gxm::TextureScan;

// The same numbers in every run.
struct Numbers {
    uint32_t state = 0x1234567u;
    uint32_t next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

// A texture's data as the game hands it over, with every row and slice padded: one vector a level of a face. Mostly
// opaque with holes, so that the smallest alpha and the grid have something to tell.
struct GameData {
    std::vector<std::vector<uint8_t>> levels;
    std::vector<gpu::SubData> subs;

    GameData(const gpu::TextureDesc& desc, Numbers& numbers) {
        const uint32_t count = jet2::gxm::texture_faces(desc) * jet2::gxm::texture_data_levels(desc);
        for (uint32_t n = 0; n < count; ++n) {
            const jet2::gxm::TextureLevel level =
                jet2::gxm::texture_level(desc, n % jet2::gxm::texture_data_levels(desc));
            const uint32_t row = level.row_bytes + 12, slice = row * level.rows + 20;
            std::vector<uint8_t> bytes(static_cast<size_t>(slice) * level.depth);
            for (uint8_t& byte : bytes) byte = numbers.next() % 7 == 0 ? static_cast<uint8_t>(numbers.next()) : 0xFF;
            levels.push_back(std::move(bytes));
            subs.push_back(gpu::SubData{levels.back().data(), row, slice});
        }
    }
};

void check_equal(const TextureScan& a, const TextureScan& b) {
    CHECK(a.min_alpha == b.min_alpha);
    CHECK(a.zero_first == b.zero_first);
    CHECK(a.texels_first == b.texels_first);
    CHECK(a.zero_rest == b.zero_rest);
    CHECK(a.texels_rest == b.texels_rest);
    REQUIRE((a.grid != nullptr) == (b.grid != nullptr));
    if (a.grid) CHECK(std::memcmp(a.grid->smallest, b.grid->smallest, sizeof a.grid->smallest) == 0);
}

}  // namespace

TEST_CASE("scans: a texture's scan of a staging block is that of the game's own pointers") {
    Numbers numbers;
    uint32_t grids = 0, holed = 0;
    for (const gpu::Format format : {gpu::FORMAT_BGRA8, gpu::FORMAT_BC1, gpu::FORMAT_BC2, gpu::FORMAT_BC3}) {
        for (const gpu::Kind kind : {gpu::KIND_2D, gpu::KIND_CUBE, gpu::KIND_3D}) {
            for (uint32_t levels = 1; levels <= 7; ++levels) {
                for (const bool made : {false, true}) {
                    CAPTURE(int{format});
                    CAPTURE(int{kind});
                    CAPTURE(levels);
                    CAPTURE(made);
                    gpu::TextureDesc desc;
                    desc.format = format;
                    desc.kind = kind;
                    desc.width = 64;
                    desc.height = kind == gpu::KIND_CUBE ? 64 : 32;
                    desc.depth = kind == gpu::KIND_3D ? 4 : 1;
                    desc.levels = levels;
                    desc.generateMips = made;
                    const GameData game(desc, numbers);
                    std::vector<uint8_t> block(jet2::gxm::texture_data_bytes(desc));
                    jet2::gxm::pack_texture_data(desc, game.subs.data(), block.data());
                    std::vector<gpu::SubData> tight;
                    jet2::gxm::tight_levels(desc, block.data(), tight);
                    REQUIRE(tight.size() == game.subs.size());
                    for (const bool census : {false, true}) {
                        const TextureScan from_game = jet2::gxm::scan_texture(desc, game.subs.data(), census);
                        check_equal(from_game, jet2::gxm::scan_texture(desc, tight.data(), census));
                        grids += from_game.grid != nullptr;
                        holed += census && from_game.zero_first != 0;
                    }
                }
            }
        }
    }
    CHECK(grids > 0);
    CHECK(holed > 0);
}

TEST_CASE("scans: an object without a scan's results proves nothing") {
    const gpu::Texture texture;
    CHECK(texture.min_alpha == 0);
    CHECK(texture.alpha_grid == nullptr);
    const gpu::Geometry geometry;
    CHECK(geometry.zero_w == 0);
    CHECK(geometry.triangle_cells.empty());
    CHECK(geometry.address_values.empty());
    for (int slot = 0; slot < 16; ++slot) {
        CAPTURE(slot);
        CHECK(geometry.min_w[slot] == -1.0f);
        CHECK(geometry.max_w[slot] == std::numeric_limits<float>::infinity());
        CHECK(jet2::gxm::vertex_input(geometry.min_w[slot], geometry.max_w[slot]) == jet2::gxm::AlphaInput::kUnknown);
        CHECK_FALSE(geometry.boxes[slot].known);
    }
    // and the two proofs take such bounds as no answer: a smallest w of -1, a texture of smallest alpha 0
    jet2::gxm::AlphaFormula formula;
    formula.known = true;
    formula.vertex = 1;
    jet2::gxm::AlphaBounds bounds;
    bounds.vertex = geometry.min_w[0];
    CHECK(jet2::gxm::prove_alpha_test(formula, bounds, 0) == jet2::gxm::AlphaDecision::kKeptVertex);
    CHECK_FALSE(jet2::gxm::alpha_is_one(formula, bounds));
    formula.vertex = 0;
    formula.texture[0] = 1;
    bounds.texture[0] = texture.min_alpha / 255.0f;
    CHECK(jet2::gxm::prove_alpha_test(formula, bounds, 0) == jet2::gxm::AlphaDecision::kKeptTexture);
    CHECK_FALSE(jet2::gxm::alpha_is_one(formula, bounds));
}
