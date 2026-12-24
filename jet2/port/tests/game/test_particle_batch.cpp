// M52 step 1 (game/particle_batch.h): one draw for a particle system. The vertex program's colour moved from the
// material's constant to v5, the declaration of the batch's vertices, and the vertices: every corner of every particle
// is the mesh's own corner with its particle's palette slot and colour, and, run through the program's addressing,
// lands where the game's one matrix a draw puts it.
#include <stdint.h>
#include <string.h>

#include <cmath>
#include <random>
#include <vector>

#include "../../game/particle_batch.h"
#include "doctest.h"

using namespace jet2::particle;

namespace {

// One NV2A instruction from the fields the patch looks at (libs/xshader of the main repository names them; the
// positions are xemu's).
struct Fields {
    uint32_t ilu = 0, mac = 0, constant = 0, input = 0, a_mux = 1, b_mux = 1, c_mux = 1;
    uint32_t out_mask = 0, out_address = 0, out_register = 1, from_ilu = 0, last = 0;
};

void put(std::vector<uint32_t>& program, const Fields& f) {
    uint32_t w[4] = {};
    w[1] = f.ilu << 25 | f.mac << 21 | f.constant << 13 | f.input << 9 | 0x1B;   // A's swizzle beside them
    w[2] = f.a_mux << 26 | 0x1Bu << 17 | f.b_mux << 11 | 0x1Bu << 2;
    w[3] = f.c_mux << 28 | f.out_mask << 12 | f.out_register << 11 | f.out_address << 3 | f.from_ilu << 2 | f.last;
    program.insert(program.end(), w, w + 4);
    program[0] += 1u << 16;
}

constexpr uint32_t kMovIlu = 1, kArl = 13, kMov = 1, kMul = 2;
constexpr uint32_t kC1 = 1 + 96, kPos = 0, kD0 = 3;

// mul r2 <- v1 c[0]; arl a0 <- r2 | mov oD0 <- c[1]; mov oPos <- v0
std::vector<uint32_t> game_like_program() {
    std::vector<uint32_t> p{0x2078};
    put(p, {0, kMul, 96, 1, 2, 3});
    Fields colour;
    colour.ilu = kMovIlu;
    colour.mac = kArl;
    colour.constant = kC1;
    colour.c_mux = 3;
    colour.out_mask = 15;
    colour.out_address = kD0;
    colour.from_ilu = 1;
    put(p, colour);
    Fields position;
    position.mac = kMov;
    position.a_mux = 2;
    position.out_mask = 15;
    position.out_address = kPos;
    position.last = 1;
    put(p, position);
    return p;
}

}  // namespace

TEST_CASE("particle batch: the program's colour is read from v5, and nothing else changes") {
    const std::vector<uint32_t> program = game_like_program();
    std::vector<uint32_t> patched(program.size(), 0);
    REQUIRE(colour_from_vertex(program.data(), patched.data(), static_cast<unsigned>(patched.size())));
    for (size_t i = 0; i < program.size(); i++) {
        CAPTURE(i);
        if (i == 1 + 4 + 1) CHECK(patched[i] == (program[i] | 5u << 9));   // the colour's instruction: V = 5
        else if (i == 1 + 4 + 3) CHECK(patched[i] == ((program[i] & ~(3u << 28)) | 2u << 28));   // C: an input
        else CHECK(patched[i] == program[i]);
    }
}

TEST_CASE("particle batch: a program that is not of that shape is not patched") {
    std::vector<uint32_t> out(64);
    std::vector<uint32_t> none{0x2078};
    Fields position;
    position.mac = kMov;
    position.a_mux = 2;
    position.out_mask = 15;
    put(none, position);
    CHECK_FALSE(colour_from_vertex(none.data(), out.data(), 64));   // nothing writes oD0 from c[1]

    std::vector<uint32_t> twice = game_like_program();
    Fields again;
    again.mac = kMov;
    again.a_mux = 2;
    again.out_mask = 1;
    again.out_address = kD0;
    put(twice, again);
    CHECK_FALSE(colour_from_vertex(twice.data(), out.data(), 64));   // a second write of oD0

    std::vector<uint32_t> small = game_like_program();
    CHECK_FALSE(colour_from_vertex(small.data(), out.data(), static_cast<unsigned>(small.size() - 1)));
    small[0] = 0x0003000F;   // not a program's header
    CHECK_FALSE(colour_from_vertex(small.data(), out.data(), 64));

    std::vector<uint32_t> reads_input = game_like_program();
    reads_input[1 + 4 + 2] = (reads_input[1 + 4 + 2] & ~(3u << 26)) | 2u << 26;   // ARL's A reads a vertex input too
    CHECK_FALSE(colour_from_vertex(reads_input.data(), out.data(), 64));
}

TEST_CASE("particle batch: the declaration is the mesh's with the colour after it, in v5") {
    const Format* two = format_of(0x1118);
    REQUIRE(two);
    CHECK(two->stride == 40);
    const uint32_t expected_two[] = {0x20000000, 0x40320000, 0x40120001, 0x40440002,
                                     0x40320003, 0x40220004, 0x40420005, 0xFFFFFFFF};
    CHECK(memcmp(two->declaration, expected_two, sizeof expected_two) == 0);
    CHECK(two->attributes == 0x3F);
    CHECK(two->index_at == 16);
    CHECK(two->index_count == 2);

    const Format* one = format_of(0x1116);
    REQUIRE(one);
    CHECK(one->stride == 36);
    const uint32_t expected_one[] = {0x20000000, 0x40320000, 0x40440001, 0x40320002,
                                     0x40220003, 0x40420005, 0xFFFFFFFF};
    CHECK(memcmp(one->declaration, expected_one, sizeof expected_one) == 0);
    CHECK(one->attributes == 0x2F);
    CHECK(one->index_at == 12);
    CHECK(one->index_count == 1);

    CHECK(format_of(0x112) == nullptr);
}

TEST_CASE("particle batch: each corner is the mesh's with its particle's slot and colour, where the game's matrix puts it") {
    std::mt19937 random(52);
    std::uniform_real_distribution<float> value(-50.0f, 50.0f);
    for (uint32_t layout : {0x1118u, 0x1116u}) {
        CAPTURE(layout);
        const Format& format = *format_of(layout);
        // five vertices, so that the indices choose; two triangles as the mesh's list draws them
        std::vector<uint8_t> vertices(5 * format.stride);
        for (unsigned v = 0; v < 5; v++) {
            uint8_t* at = vertices.data() + v * format.stride;
            for (unsigned b = 0; b + 4 <= format.stride; b += 4) {
                const float f = value(random);
                memcpy(at + b, &f, 4);
            }
            memset(at + format.index_at, 0, 4);
            at[format.index_at + 3] = 9;   // a byte the program does not read stays
        }
        const uint16_t indices[kCorners] = {1, 2, 3, 3, 2, 4};
        Quads quads;
        REQUIRE(quads.begin(format, vertices.data(), indices, 0.25f, 0.5f, 0.75f));

        float matrices[kMatrixSlots][16];
        float alphas[kMatrixSlots];
        for (unsigned k = 0; k < kMatrixSlots; k++) {
            for (float& m : matrices[k]) m = value(random);
            alphas[k] = static_cast<float>(random() & 255) * 0.003921569f;
            CHECK(quads.count() == k);
            CHECK_FALSE(quads.full());
            quads.add(alphas[k]);
        }
        CHECK(quads.full());
        CHECK(quads.vertex_count() == kMatrixSlots * kCorners);
        CHECK(quads.stride() == format.stride + 16);

        for (unsigned k = 0; k < kMatrixSlots; k++) {
            for (unsigned c = 0; c < kCorners; c++) {
                CAPTURE(k);
                CAPTURE(c);
                const uint8_t* out = quads.data() + (k * kCorners + c) * quads.stride();
                const uint8_t* source = vertices.data() + indices[c] * format.stride;
                for (unsigned b = 0; b < format.stride; b++) {
                    if (b >= format.index_at && b < format.index_at + format.index_count) CHECK(out[b] == k);
                    else CHECK(out[b] == source[b]);
                }
                float colour[4];
                memcpy(colour, out + format.stride, 16);
                CHECK(colour[0] == 0.25f);
                CHECK(colour[1] == 0.5f);
                CHECK(colour[2] == 0.75f);
                CHECK(colour[3] == alphas[k]);
                for (unsigned b = 0; b < format.index_count; b++) {
                    // the program: r2 = v_index * c[0].x (1024), a0 = floor(r2), and the matrix is c[a0 + 11..14],
                    // register r of it the matrix's column r (CVertexShader::SetShaderConstant's mode 2)
                    const float r2 = (out[format.index_at + b] * (1.0f / 255.0f)) * 1024.0f;
                    const int a0 = static_cast<int>(std::floor(r2));
                    REQUIRE(a0 == static_cast<int>(4 * k));
                    float position[3];
                    memcpy(position, source, 12);
                    for (unsigned column = 0; column < 4; column++) {
                        const unsigned slot = static_cast<unsigned>(a0) / 4;
                        const float program = position[0] * matrices[slot][column] +
                                              position[1] * matrices[slot][4 + column] +
                                              position[2] * matrices[slot][8 + column] + matrices[slot][12 + column];
                        const float game = position[0] * matrices[k][column] + position[1] * matrices[k][4 + column] +
                                           position[2] * matrices[k][8 + column] + matrices[k][12 + column];
                        CHECK(program == game);
                    }
                }
            }
        }
        quads.clear();
        CHECK(quads.count() == 0);
        quads.add(1.0f);
        CHECK(quads.data()[format.index_at] == 0);
    }
}

TEST_CASE("particle batch: a mesh with a corner on another bone is not batched") {
    for (uint32_t layout : {0x1118u, 0x1116u}) {
        const Format& format = *format_of(layout);
        std::vector<uint8_t> vertices(4 * format.stride, 0);
        const uint16_t indices[kCorners] = {0, 1, 2, 2, 1, 3};
        Quads quads;
        CHECK(quads.begin(format, vertices.data(), indices, 1, 1, 1));
        for (unsigned b = 0; b < format.index_count; b++) {
            vertices[2 * format.stride + format.index_at + b] = 1;
            CHECK_FALSE(quads.begin(format, vertices.data(), indices, 1, 1, 1));
            vertices[2 * format.stride + format.index_at + b] = 0;
        }
    }
}
