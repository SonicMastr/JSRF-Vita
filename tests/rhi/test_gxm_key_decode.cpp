#include <doctest/doctest.h>
#include "gxm/m17/program_keys.h"
#include "gxm/m17/miss_policy.h"
#include <string>
#include <vector>

// decode_key is the exact inverse of encode_key for every key family (plan Task 22: the bank builder, Task 24, and the
// collector's identity files read keys back from their canonical bytes), and key_hex is the one spelling of those bytes
// that the miss file and the identity files share.
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {

// Encodes, decodes, and checks the result is the same key and re-encodes to the same bytes.
template <class Key>
void check_round_trip(const Key& key) {
    const std::vector<uint8_t> bytes = encode_key(key);
    Key decoded;
    REQUIRE(decode_key(bytes, decoded));
    CHECK(decoded == key);
    CHECK(encode_key(decoded) == bytes);
}

VertexProgramKey nv2a_key(Lowering lowering, bool points, std::vector<uint32_t> words) {
    VertexProgramKey key;
    key.family = Family::Nv2aVertex;
    key.lowering = lowering;
    key.points = points;
    key.xvs = std::move(words);
    return key;
}

FragmentProgramKey combiner_key() {
    FragmentProgramKey key;
    key.family = Family::Combiner;
    for (size_t i = 0; i < key.combiner.words.size(); ++i) key.combiner.words[i] = 0x01020304u * uint32_t(i + 1);
    key.combiner.lod_free = 0x05;
    key.combiner.unit_q = 0x0A;
    key.certified_alpha = CompareFunc::GreaterEqual;
    key.reads[0] = {BiasForm::ControlWord, true, false, false};
    key.reads[1] = {BiasForm::ShaderBias, false, true, true};
    key.reads[3] = {BiasForm::Dropped, true, true, true};
    return key;
}

FragmentProgramKey stage_key() {
    FragmentProgramKey key;
    key.family = Family::Stage;
    for (size_t i = 0; i < key.stage.values.size(); ++i) key.stage.values[i] = uint8_t(0x10 + i);
    key.stage.lod_free = 0x03;
    key.certified_alpha = CompareFunc::Always;
    key.stage.values.back() = uint8_t(key.certified_alpha);
    key.reads[2] = {BiasForm::ShaderBias, true, false, true};
    return key;
}

}  // namespace

TEST_CASE("GXM key decode: NV2A vertex keys round-trip") {
    check_round_trip(nv2a_key(Lowering::Strict, false, {0x2078u | (1u << 16), 1, 2, 3, 0xFFFFFFFFu}));
    check_round_trip(nv2a_key(Lowering::Bounded, false, {7, 8, 9, 10}));
    check_round_trip(nv2a_key(Lowering::Strict, true, {0x80000000u, 0}));
    check_round_trip(nv2a_key(Lowering::Bounded, true, std::vector<uint32_t>(136, 0x12345678u)));
    check_round_trip(nv2a_key(Lowering::Strict, false, {}));   // no words: a draw without vertex data
    check_round_trip(nv2a_key(Lowering::Native, false, {7, 8, 9, 10}));   // spec M27-D2
    check_round_trip(nv2a_key(Lowering::Native, true, {11}));
    // The GLES2-arithmetic twin of --gxm-gles2-compat (M17-D1).
    VertexProgramKey twin = nv2a_key(Lowering::Bounded, true, {7, 8, 9});
    twin.gles2_arithmetic = true;
    check_round_trip(twin);
}

TEST_CASE("GXM key decode: every fixed-function vertex key round-trips") {
    int count = 0;
    for (int mode = 0; mode < 2; ++mode)
    for (int lighting = 0; lighting < 2; ++lighting)
    for (int source0 = 0; source0 < 3; ++source0)
    for (int source1 = 0; source1 < 3; ++source1)
    for (int matrix = 0; matrix < 4; ++matrix)
    for (int flags = 0; flags < 64; ++flags) {
        VertexProgramKey key;
        key.family = Family::FixedVertex;
        key.fixed.mode = VertexMode(mode);
        key.fixed.lighting = lighting != 0;
        key.fixed.tex_source[0] = TexSource(source0);
        key.fixed.tex_source[1] = TexSource(source1);
        key.fixed.tex_matrix[0] = (matrix & 1) != 0;
        key.fixed.tex_matrix[1] = (matrix & 2) != 0;
        key.fixed.diffuse_d3dcolor = (flags & 1) != 0;
        key.fixed.specular_d3dcolor = (flags & 2) != 0;
        key.fixed.point_size_input = (flags & 4) != 0;
        key.fixed.points = (flags & 8) != 0;
        key.fixed.stage_fragment = (flags & 16) != 0;
        key.fixed.gles2_arithmetic = (flags & 32) != 0;
        key.points = key.fixed.points;   // the derivation sets both (program_keys.cpp vertex_key)
        check_round_trip(key);
        ++count;
    }
    CHECK(count == 2 * 2 * 3 * 3 * 4 * 64);
}

TEST_CASE("GXM key decode: a decoded fixed-function key carries the primitive class like a derived one") {
    VertexProgramKey key;
    key.family = Family::FixedVertex;
    key.fixed.points = true;
    key.points = true;
    VertexProgramKey decoded;
    REQUIRE(decode_key(encode_key(key), decoded));
    CHECK(decoded.points);
    CHECK(decoded.fixed.points);
}

TEST_CASE("GXM key decode: combiner and stage keys round-trip") {
    check_round_trip(combiner_key());
    check_round_trip(stage_key());
    check_round_trip(FragmentProgramKey{});                         // all defaults, a combiner
    FragmentProgramKey stage_default;
    stage_default.family = Family::Stage;
    check_round_trip(stage_default);
    for (int alpha = 0; alpha < 8; ++alpha) {
        FragmentProgramKey key = combiner_key();
        key.certified_alpha = CompareFunc(alpha);
        check_round_trip(key);
    }
    for (int bias = 0; bias < 3; ++bias)
        for (int flags = 0; flags < 8; ++flags) {
            FragmentProgramKey key = stage_key();
            key.reads[1] = {BiasForm(bias), (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0};
            check_round_trip(key);
        }
}

TEST_CASE("GXM key decode: bytes the encoding cannot produce are refused") {
    const std::vector<uint8_t> nv2a = encode_key(nv2a_key(Lowering::Bounded, false, {1, 2, 3}));
    const std::vector<uint8_t> fixed = [] {
        VertexProgramKey key;
        key.family = Family::FixedVertex;
        return encode_key(key);
    }();
    const std::vector<uint8_t> combiner = encode_key(combiner_key());
    const std::vector<uint8_t> stage = encode_key(stage_key());

    VertexProgramKey vertex;
    FragmentProgramKey fragment;
    // Nothing, and every truncation of every family.
    CHECK_FALSE(decode_key(std::vector<uint8_t>{}, vertex));
    CHECK_FALSE(decode_key(std::vector<uint8_t>{}, fragment));
    for (size_t size = 0; size < nv2a.size(); ++size)
        CHECK_FALSE(decode_key(std::vector<uint8_t>(nv2a.begin(), nv2a.begin() + size), vertex));
    for (size_t size = 0; size < fixed.size(); ++size)
        CHECK_FALSE(decode_key(std::vector<uint8_t>(fixed.begin(), fixed.begin() + size), vertex));
    for (size_t size = 0; size < combiner.size(); ++size)
        CHECK_FALSE(decode_key(std::vector<uint8_t>(combiner.begin(), combiner.begin() + size), fragment));
    for (size_t size = 0; size < stage.size(); ++size)
        CHECK_FALSE(decode_key(std::vector<uint8_t>(stage.begin(), stage.begin() + size), fragment));
    // A trailing byte.
    for (const auto* bytes : {&nv2a, &fixed}) {
        std::vector<uint8_t> longer = *bytes;
        longer.push_back(0);
        CHECK_FALSE(decode_key(longer, vertex));
    }
    for (const auto* bytes : {&combiner, &stage}) {
        std::vector<uint8_t> longer = *bytes;
        longer.push_back(0);
        CHECK_FALSE(decode_key(longer, fragment));
    }
    // A vertex key is not a fragment key and the other way round.
    CHECK_FALSE(decode_key(combiner, vertex));
    CHECK_FALSE(decode_key(stage, vertex));
    CHECK_FALSE(decode_key(nv2a, fragment));
    CHECK_FALSE(decode_key(fixed, fragment));

    auto with = [](std::vector<uint8_t> bytes, size_t at, uint8_t value) {
        bytes.at(at) = value;
        return bytes;
    };
    // NV2A: u8 family, u8 lowering, u8 points, u8 gles2_arithmetic, u32 word count.
    CHECK_FALSE(decode_key(with(nv2a, 1, 3), vertex));    // lowering: Strict 0, Bounded 1, Native 2 (spec M27-D2)
    CHECK_FALSE(decode_key(with(nv2a, 2, 2), vertex));    // points
    CHECK_FALSE(decode_key(with(nv2a, 3, 2), vertex));    // gles2_arithmetic
    CHECK_FALSE(decode_key(with(nv2a, 4, 4), vertex));    // a word count that does not match the bytes
    CHECK_FALSE(decode_key(with(nv2a, 7, 0xFF), vertex)); // a huge word count must not allocate
    // Fixed: u8 family, mode, lighting, tex_source[2], tex_matrix[2], diffuse, specular, point size, points,
    // stage_fragment, gles2_arithmetic.
    CHECK_FALSE(decode_key(with(fixed, 1, 2), vertex));   // mode Nv2a is not a fixed-function mode
    for (size_t at : {2u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u})
        CHECK_FALSE(decode_key(with(fixed, at, 2), vertex));   // booleans
    CHECK_FALSE(decode_key(with(fixed, 3, 3), vertex));   // tex_source
    CHECK_FALSE(decode_key(with(fixed, 4, 3), vertex));
    // Fragment: u8 family, u8 certified_alpha, four times (bias, flags).
    CHECK_FALSE(decode_key(with(combiner, 1, 8), fragment));    // a compare function
    CHECK_FALSE(decode_key(with(combiner, 2, 3), fragment));    // a bias form
    CHECK_FALSE(decode_key(with(combiner, 3, 8), fragment));    // a flag bit that does not exist
    CHECK_FALSE(decode_key(with(stage, 0, 4), fragment));       // a family that is not a fragment family
    CHECK_FALSE(decode_key(with(combiner, 0, 0), fragment));    // an NV2A vertex family byte
    CHECK_FALSE(decode_key(with(combiner, 0, 1), fragment));
    // The output is left alone when decoding fails.
    VertexProgramKey untouched = nv2a_key(Lowering::Bounded, true, {42});
    CHECK_FALSE(decode_key(with(nv2a, 1, 3), untouched));
    CHECK(untouched == nv2a_key(Lowering::Bounded, true, {42}));
}

TEST_CASE("GXM key decode: a key's hex is the miss file's hex") {
    const VertexProgramKey vertex = nv2a_key(Lowering::Strict, false, {0xDEADBEEFu, 1});
    const FragmentProgramKey fragment = combiner_key();
    // The one spelling: lower-case hex of the canonical bytes, after the miss file's kind word.
    CHECK(key_text(vertex) == "vertex " + key_hex(encode_key(vertex)));
    CHECK(key_text(fragment) == "fragment " + key_hex(encode_key(fragment)));
    CHECK(key_hex({0x00, 0x0f, 0xa5, 0xff}) == "000fa5ff");
    CHECK(key_hex({}) == "");

    std::vector<uint8_t> bytes;
    REQUIRE(parse_key_hex(key_hex(encode_key(vertex)), bytes));
    CHECK(bytes == encode_key(vertex));
    REQUIRE(parse_key_hex("00FF", bytes));    // upper case is read, though never written
    CHECK(bytes == std::vector<uint8_t>{0x00, 0xFF});
    CHECK_FALSE(parse_key_hex("abc", bytes));   // odd length
    CHECK_FALSE(parse_key_hex("zz", bytes));
    CHECK_FALSE(parse_key_hex("0x00", bytes));
    CHECK_FALSE(parse_key_hex("00 11", bytes));
}
