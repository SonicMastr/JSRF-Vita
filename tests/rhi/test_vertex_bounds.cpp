// The bounded-attribute scan (rhi/vertex_bounds.h): one inline pass over the vertex bytes that must select exactly what
// the per-attribute xshader::vertex_values_bounded scan selected. The old scan is kept below as the oracle.
#include <doctest/doctest.h>
#include <rhi/vertex_bounds.h>
#include <rhi/vertex_payload.h>
#include <xshader/gpu_vertex.h>
#include "../xshader/microcode_builder.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

namespace {

// The pre-change implementation of rhi::vertex_attributes_bounded (libs/rhi/src/vertex_payload.cpp): one memcpy and one
// out-of-line xshader call per attribute of every vertex. Test oracle only.
bool oracle_vertex_bounded(const uint8_t* bytes, const rhi::VertexLayout& layout) {
    bool bounded = true;
    for (size_t i = 0; i < layout.count && i < 8; ++i) {
        const auto& attribute = layout.attributes[i];
        if (attribute.type == rhi::AttribType::UByte4Norm) continue;
        const size_t lanes = size_t(attribute.type) + 1;
        float values[4];
        std::memcpy(values, bytes + attribute.offset, lanes * sizeof(float));
        bounded &= xshader::vertex_values_bounded(values, lanes);
    }
    return bounded;
}
bool oracle_bounded(const uint8_t* vertices, size_t count, const rhi::VertexLayout& layout) {
    bool bounded = true;
    for (size_t vertex = 0; vertex < count; ++vertex)
        bounded &= oracle_vertex_bounded(vertices + vertex * layout.stride, layout);
    return bounded;
}
bool oracle_bounded(const uint8_t* vertices, const uint16_t* order, size_t count, const rhi::VertexLayout& layout) {
    bool bounded = true;
    for (size_t i = 0; i < count; ++i)
        bounded &= oracle_vertex_bounded(vertices + size_t(order[i]) * layout.stride, layout);
    return bounded;
}

float from_bits(uint32_t bits) { float value; std::memcpy(&value, &bits, 4); return value; }

struct Random {
    uint64_t state;
    uint32_t next() { // xorshift64*: fixed seeds keep a failure reproducible
        state ^= state >> 12; state ^= state << 25; state ^= state >> 27;
        return uint32_t((state * 0x2545F4914F6CDD1DULL) >> 32);
    }
    uint32_t below(uint32_t limit) { return next() % limit; }
};

// The values that decide the predicate: either side of the 2^24 limit, NaNs of both kinds, infinities, zeros, subnormals.
const uint32_t kInteresting[] = {
    0x00000000u, 0x80000000u, 0x00000001u, 0x007FFFFFu, 0x00800000u, 0x3F800000u, 0xBF800000u,
    0x4B7FFFFFu, 0x4B800000u, 0x4B800001u, 0xCB7FFFFFu, 0xCB800000u, 0xCB800001u, // 2^24 and its neighbours, both signs
    0x7F7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7F800001u, 0x7FC00000u, 0xFFC00000u, 0x7FFFFFFFu, 0xFFFFFFFFu,
};
}

// The scan's predicate on one lane word: the sign-cleared bits against the limit (rhi/vertex_bounds.cpp keeps the maximum of
// these over all lanes, which is the same decision as the AND of the per-lane verdicts because the predicate is a threshold).
bool scan_predicate(uint32_t bits) { return (bits & 0x7FFFFFFFu) <= xshader::kBoundedMagnitudeBits; }

TEST_CASE("the bounded predicate on float bits matches xshader::vertex_value_bounded on a dense sweep of float32") {
    static_assert(xshader::kBoundedMagnitudeBits == 0x4B800000u, "2^24 as float32 bits");
    // Not all 2^32 patterns (that test is the next one, skipped by default: tens of seconds in a debug build, since
    // the oracle is an out-of-line call). The oracle is a pure function of the bits, so the sweep takes: every sign and
    // exponent with the mantissas that matter (zero, one, every single bit, every run of low ones, all-ones, and
    // their neighbours), +-70000 patterns around each boundary (the limit, 0, infinity/NaN), and 2M random patterns.
    std::vector<uint32_t> patterns;
    Random rng{0xB0B0B0B};
    std::vector<uint32_t> mantissas = {0, 1, 2, 3, 0x7FFFFF, 0x7FFFFE, 0x7FFFFD, 0x400000, 0x400001, 0x3FFFFF};
    for (uint32_t k = 0; k < 23; ++k)
        for (int delta = -1; delta <= 1; ++delta) {
            mantissas.push_back(((1u << k) + uint32_t(delta)) & 0x7FFFFF);
            mantissas.push_back(((1u << k) - 1u + uint32_t(delta)) & 0x7FFFFF);
        }
    for (uint32_t sign = 0; sign < 2; ++sign)
        for (uint32_t exponent = 0; exponent < 256; ++exponent) {
            for (uint32_t mantissa : mantissas) patterns.push_back((sign << 31) | (exponent << 23) | mantissa);
            for (int i = 0; i < 64; ++i) patterns.push_back((sign << 31) | (exponent << 23) | (rng.next() & 0x7FFFFF));
        }
    for (uint32_t center : {0x4B800000u, 0xCB800000u, 0x00000000u, 0x80000000u, 0x7F800000u, 0xFF800000u, 0x00800000u})
        for (int delta = -70000; delta <= 70000; ++delta) patterns.push_back(center + uint32_t(delta));
    for (int i = 0; i < 2000000; ++i) patterns.push_back(rng.next());
    uint64_t mismatches = 0;
    for (uint32_t bits : patterns) mismatches += xshader::vertex_value_bounded(from_bits(bits)) != scan_predicate(bits);
    CHECK(mismatches == 0);
}

TEST_CASE("the bounded predicate on float bits matches xshader::vertex_value_bounded for every one of 2^32 float32 patterns"
          * doctest::skip()) {
    // Run on demand: jsrf_tests --no-skip -tc="*every one of 2^32*". Measured 6 to 25 s on 16 threads in a debug build.
    const unsigned threads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::atomic<uint64_t> mismatches{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            uint64_t local = 0;
            // Interleaved 64K-pattern blocks: every thread covers the whole range (all exponents, signs, mantissas).
            for (uint64_t block = t; block < (uint64_t(1) << 32) / 65536; block += threads)
                for (uint32_t i = 0; i < 65536; ++i) {
                    const uint32_t bits = uint32_t(block * 65536 + i);
                    local += xshader::vertex_value_bounded(from_bits(bits)) != scan_predicate(bits);
                }
            mismatches += local;
        });
    for (auto& thread : pool) thread.join();
    CHECK(mismatches.load() == 0);
}

TEST_CASE("the scan decides one lane like xshader::vertex_value_bounded, in every lane of every vector path") {
    // Four 4-float layouts: aligned stride 16 (word path), padded stride 36, unaligned offset (generic path), Float1 tail.
    struct Shape { uint16_t stride; uint16_t offset; rhi::AttribType type; };
    const Shape shapes[] = {
        {16, 0, rhi::AttribType::Float4}, {36, 8, rhi::AttribType::Float4}, {21, 5, rhi::AttribType::Float4},
        {20, 16, rhi::AttribType::Float1}, {12, 4, rhi::AttribType::Float2}, {132, 128, rhi::AttribType::Float1},
        {128, 124, rhi::AttribType::Float1}, {7, 3, rhi::AttribType::Float1},
    };
    Random rng{0x1234567};
    std::vector<uint32_t> patterns(std::begin(kInteresting), std::end(kInteresting));
    for (uint32_t exponent = 0; exponent < 256; ++exponent)       // every exponent, both signs, edge mantissas
        for (uint32_t mantissa : {0u, 1u, 0x400000u, 0x7FFFFFu})
            for (uint32_t sign : {0u, 1u})
                patterns.push_back((sign << 31) | (exponent << 23) | mantissa);
    for (int i = 0; i < 20000; ++i) patterns.push_back(rng.next());
    for (const auto& shape : shapes) {
        rhi::VertexLayout layout;
        layout.stride = shape.stride; layout.count = 1;
        layout.attributes[0] = {rhi::AttribSlot(0), shape.type, shape.offset};
        const size_t lanes = size_t(shape.type) + 1;
        const rhi::VertexBoundsScan scan(layout);
        std::vector<uint8_t> bytes(shape.stride + 4, 0xFF); // bytes outside the attribute are NaN as floats
        for (size_t lane = 0; lane < lanes; ++lane)
            for (uint32_t bits : patterns) {
                std::fill(bytes.begin(), bytes.end(), uint8_t(0xFF));
                for (size_t other = 0; other < lanes; ++other) std::memcpy(&bytes[shape.offset + other * 4], "\0\0\0\0", 4);
                std::memcpy(&bytes[shape.offset + lane * 4], &bits, 4);
                const bool expected = xshader::vertex_value_bounded(from_bits(bits));
                if (scan.bounded(bytes.data(), 1) != expected) {
                    CAPTURE(shape.stride); CAPTURE(shape.offset); CAPTURE(lane); CAPTURE(bits);
                    FAIL_CHECK("scan disagrees with vertex_value_bounded");
                    return;
                }
            }
    }
}

TEST_CASE("the scan agrees with the oracle on whole runs of consecutive float patterns") {
    // Float4 at stride 16 over 2^32 patterns, 4096 per call: the scan's verdict on a block is the AND of its values.
    rhi::VertexLayout layout;
    layout.stride = 16; layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float4, 0};
    const rhi::VertexBoundsScan scan(layout);
    const unsigned threads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::atomic<uint64_t> mismatches{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            std::vector<uint32_t> words(16384);
            uint64_t local = 0;
            const uint64_t blocks = (uint64_t(1) << 32) / words.size();
            // Sparse: every 257th block (about two blocks per sign and exponent) keeps the test under a second. Four more
            // blocks end exactly on, or run one past, 2^24 and -2^24: the first of each pair is entirely bounded
            // (its last word is the limit itself), the second has one unbounded word at its end.
            const uint64_t limit = xshader::kBoundedMagnitudeBits;
            const uint64_t special[] = {limit - words.size() + 1, limit - words.size() + 2,
                                        (limit | 0x80000000ull) - words.size() + 1,
                                        (limit | 0x80000000ull) - words.size() + 2};
            const uint64_t sparse = blocks / 257 + 1;
            for (uint64_t index = t; index < sparse + 4; index += threads) {
                const uint64_t first = index < sparse ? index * 257 * words.size() : special[index - sparse];
                for (uint32_t i = 0; i < words.size(); ++i) words[i] = uint32_t(first + i);
                const auto* bytes = reinterpret_cast<const uint8_t*>(words.data());
                bool expected = true;
                for (uint32_t word : words) expected &= xshader::vertex_value_bounded(from_bits(word));
                local += scan.bounded(bytes, words.size() / 4) != expected;
            }
            mismatches += local;
        });
    for (auto& thread : pool) thread.join();
    CHECK(mismatches.load() == 0);
}

TEST_CASE("random layouts and vertex data select exactly what the per-attribute scan selected") {
    Random rng{0xC0FFEE};
    const rhi::AttribType types[] = {rhi::AttribType::Float1, rhi::AttribType::Float2, rhi::AttribType::Float3,
                                     rhi::AttribType::Float4, rhi::AttribType::UByte4Norm};
    size_t bounded_cases = 0, unbounded_cases = 0, word_path = 0;
    for (int round = 0; round < 4000; ++round) {
        rhi::VertexLayout layout;
        const bool aligned = rng.below(4) != 0;                       // mostly 4-byte layouts, some odd ones
        layout.stride = uint16_t(aligned ? 4 * (1 + rng.below(40)) : 3 + rng.below(150));
        layout.count = uint8_t(1 + rng.below(8));
        for (size_t i = 0; i < layout.count; ++i) {
            auto type = types[rng.below(5)];
            const size_t size = type == rhi::AttribType::UByte4Norm ? 4 : (size_t(type) + 1) * 4;
            if (size > layout.stride) type = rhi::AttribType::UByte4Norm;
            const size_t bytes = type == rhi::AttribType::UByte4Norm ? 4 : (size_t(type) + 1) * 4;
            if (bytes > layout.stride) { layout.count = uint8_t(i); break; }
            size_t offset = rng.below(uint32_t(layout.stride - bytes + 1));
            if (aligned) offset &= ~size_t(3);
            layout.attributes[i] = {rhi::AttribSlot(i), type, uint16_t(offset)};
        }
        if (!layout.count) continue;
        const size_t vertices = 1 + rng.below(40);
        std::vector<uint8_t> bytes(vertices * layout.stride);
        for (auto& byte : bytes) byte = uint8_t(rng.next());
        // Mostly bounded floats; padding and UByte4 bytes stay random (NaN-looking), which no attribute reads.
        for (size_t v = 0; v < vertices; ++v)
            for (size_t i = 0; i < layout.count; ++i) {
                const auto& a = layout.attributes[i];
                if (a.type == rhi::AttribType::UByte4Norm) continue;
                for (size_t lane = 0; lane <= size_t(a.type); ++lane) {
                    uint32_t bits;
                    const float value = float(int(rng.below(2001)) - 1000) * 0.37f;
                    std::memcpy(&bits, &value, 4);
                    std::memcpy(&bytes[v * layout.stride + a.offset + lane * 4], &bits, 4);
                }
            }
        // Sometimes inject one exceptional value into a float lane (at any vertex, including the first and last).
        if (rng.below(3) != 0) {
            const size_t v = rng.below(uint32_t(vertices));
            const auto& a = layout.attributes[rng.below(layout.count)];
            if (a.type != rhi::AttribType::UByte4Norm) {
                const uint32_t bits = kInteresting[rng.below(uint32_t(std::size(kInteresting)))];
                std::memcpy(&bytes[v * layout.stride + a.offset + rng.below(uint32_t(a.type) + 1) * 4], &bits, 4);
            }
        }
        const rhi::VertexBoundsScan scan(layout);
        word_path += scan.word_masked();
        const bool expected = oracle_bounded(bytes.data(), vertices, layout);
        CAPTURE(round); CAPTURE(layout.stride); CAPTURE(int(layout.count));
        CHECK(scan.bounded(bytes.data(), vertices) == expected);
        CHECK(rhi::vertex_attributes_bounded(bytes.data(), vertices, layout) == expected);
        CHECK(rhi::vertex_attributes_bounded(bytes.data(), 0, layout));
        // Indexed (compacted) draws: any order, repeats allowed, a subset of the vertices.
        std::vector<uint16_t> order(1 + rng.below(30));
        for (auto& index : order) index = uint16_t(rng.below(uint32_t(vertices)));
        const bool expected_indexed = oracle_bounded(bytes.data(), order.data(), order.size(), layout);
        CHECK(scan.bounded(bytes.data(), order.data(), order.size()) == expected_indexed);
        CHECK(rhi::vertex_attributes_bounded(bytes.data(), order.data(), order.size(), layout) == expected_indexed);
        (expected ? bounded_cases : unbounded_cases) += 1;
    }
    // The cases must exercise both verdicts and the word-mask path, or the test proves little.
    CHECK(bounded_cases > 200);
    CHECK(unbounded_cases > 200);
    CHECK(word_path > 500);
}

TEST_CASE("the scan reads nothing outside the vertices it is given") {
    // FLOAT3 at 0 and a FLOAT2 at 20 of a 32-byte vertex: the last vertex ends exactly at the buffer's end, with a
    // guard of NaN bytes on both sides that a scan reading past a vertex would find.
    rhi::VertexLayout layout;
    layout.stride = 32; layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot(1), rhi::AttribType::Float2, 20};
    std::vector<uint8_t> buffer(64 + 3 * 32, 0xFF);
    uint8_t* vertices = buffer.data() + 32;
    for (size_t v = 0; v < 3; ++v) {
        std::memset(vertices + v * 32, 0, 32);
        std::memset(vertices + v * 32 + 12, 0xFF, 8); // bytes 12..19: padding no attribute reads
        std::memset(vertices + v * 32 + 28, 0xFF, 4);
    }
    const rhi::VertexBoundsScan scan(layout);
    CHECK(scan.bounded(vertices, 3));
    CHECK(scan.bounded(vertices, 0));
}

TEST_CASE("the scan is exact when an attribute reads past the stride") {
    // A malformed layout: the old scan read through to the next vertex, so the new one must too.
    rhi::VertexLayout layout;
    layout.stride = 8; layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float4, 0};
    std::vector<uint8_t> bytes(3 * 8 + 8, 0);
    const rhi::VertexBoundsScan scan(layout);
    CHECK(scan.bounded(bytes.data(), 2) == oracle_bounded(bytes.data(), 2, layout));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::memcpy(bytes.data() + 8 + 4, &nan, 4); // lane 3 of vertex 0 is lane 1 of vertex 1
    CHECK(scan.bounded(bytes.data(), 2) == oracle_bounded(bytes.data(), 2, layout));
    CHECK_FALSE(scan.bounded(bytes.data(), 2));
    CHECK(scan.bounded(bytes.data(), 1) == oracle_bounded(bytes.data(), 1, layout));
}

namespace {
// A snapshot that has a bounded program: out = c59 * v3 + c59, one constant slot bound.
std::shared_ptr<const rhi::VertexProgramSnapshot> bounded_snapshot(bool with_bounded_program) {
    xshader::Instruction ins;
    ins.mac = xshader::MacOp::Mad; ins.a.type = xshader::RegType::Input;
    ins.b.type = ins.c.type = xshader::RegType::Constant;
    ins.input_index = 3; ins.constant_index = -37;
    ins.output = xshader::Output::Pos; ins.output_mask = 15; ins.final = true;
    xshader::VertexGlslLimits limits;
    if (with_bounded_program) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create(xshader::Program{{ins}}, limits, reason);
    REQUIRE_MESSAGE(bool(snapshot), reason);
    return snapshot;
}
}

TEST_CASE("a deferred draw owns its constants, decides nothing until resolved, and never reads vertices it need not") {
    const auto both = bounded_snapshot(true);
    const auto strict = bounded_snapshot(false);
    REQUIRE(both->bounded_lowering() != nullptr);
    rhi::VertexLayout layout;
    layout.stride = 16; layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float4, 0};
    // A pointer that cannot be read: a resolve that scanned it would crash, so reaching it is a failure.
    const auto* unreadable = reinterpret_cast<const uint8_t*>(sizeof(void*));
    float constants[192][4]{};
    std::string reason;
    const size_t slot = both->lowered().constants.at(0);
    for (float bad : {std::numeric_limits<float>::quiet_NaN(), std::nextafter(0x1p24f, 1.0e30f),
                      -std::numeric_limits<float>::infinity()}) {
        constants[slot][2] = bad;
        auto data = rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason, 9);
        REQUIRE(bool(data));
        CHECK(&data->lowering() == &both->lowered());                   // unresolved: strict
        CHECK(std::memcmp(data->constants()[0].data(), constants[slot], 16) == 0);
        CHECK(data->constant_generation() == 9);
        // Unbounded constants decide it without touching the vertices, and the decision sticks.
        CHECK(&data->resolve_lowering(unreadable, 1000, layout) == &both->lowered());
        CHECK(&data->lowering() == &both->lowered());
    }
    constants[slot][2] = 0;
    // No bounded program: decided strict at creation (a build without the option never defers anything).
    auto no_program = rhi::VertexDrawData::create_deferred(strict, constants, 640, 480, 1, reason);
    REQUIRE(bool(no_program));
    CHECK(&no_program->lowering() == &strict->lowered());
    CHECK(&no_program->resolve_lowering(unreadable, 1000, layout) == &strict->lowered());
    // A refused draw is refused with the reason, before any vertex could have been copied.
    CHECK_FALSE(bool(rhi::VertexDrawData::create_deferred(both, constants, 0, 480, 1, reason)));
    CHECK(reason == "vertex snapshot has invalid target dimensions");
    CHECK_FALSE(bool(rhi::VertexDrawData::create_deferred(nullptr, constants, 640, 480, 1, reason)));
    CHECK(reason == "vertex snapshot has no program");
}

TEST_CASE("a deferred draw resolves to the bounded program exactly when its constants and vertex bytes are bounded") {
    const auto both = bounded_snapshot(true);
    rhi::VertexLayout layout;
    layout.stride = 16; layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float4, 0};
    float vertices[3][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}};
    const auto* bytes = reinterpret_cast<const uint8_t*>(vertices);
    float constants[192][4]{};
    constants[both->lowered().constants.at(0)][0] = 0x1p24f;   // the limit itself is bounded
    std::string reason;
    const auto resolves_bounded = [&](size_t count) {
        auto data = rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason);
        REQUIRE(bool(data));
        return &data->resolve_lowering(bytes, count, layout) == both->bounded_lowering();
    };
    CHECK(resolves_bounded(3));
    vertices[1][2] = std::numeric_limits<float>::infinity();
    CHECK_FALSE(resolves_bounded(3));
    CHECK(resolves_bounded(1));                          // vertex 1 is not drawn
    CHECK(resolves_bounded(0));
    // The decision is made once: later calls with other bytes return it.
    auto data = rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason);
    CHECK(&data->resolve_lowering(bytes, 3, layout) == &both->lowered());
    vertices[1][2] = 2;
    CHECK(&data->resolve_lowering(bytes, 3, layout) == &both->lowered());
    CHECK(&data->lowering() == &both->lowered());
    CHECK(&data->resolve_lowering_proved(true) == &both->lowered());   // a verdict cannot change a decision either
    // A verdict from the caller decides with the constants: a bounded verdict needs bounded constants too.
    auto proved = rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason);
    CHECK(proved->lowering_pending());
    CHECK(&proved->resolve_lowering_proved(true) == both->bounded_lowering());
    CHECK_FALSE(proved->lowering_pending());
    CHECK(&proved->resolve_lowering(bytes, 3, layout) == both->bounded_lowering());
    CHECK(&rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason)->resolve_lowering_proved(false) ==
          &both->lowered());
    float unbounded_constants[192][4]{};
    unbounded_constants[both->lowered().constants.at(0)][1] = std::numeric_limits<float>::infinity();
    CHECK(&rhi::VertexDrawData::create_deferred(both, unbounded_constants, 640, 480, 1, reason)
               ->resolve_lowering_proved(true) == &both->lowered());
    // The VertexConstantRegisters overload decides the same, and create() with a verdict is the eager form.
    rhi::VertexConstantRegisters registers;
    auto from_registers = rhi::VertexDrawData::create_deferred(both, registers, 640, 480, 1, reason);
    REQUIRE(bool(from_registers));
    CHECK(&from_registers->resolve_lowering(bytes, 3, layout) == both->bounded_lowering());
    CHECK(&rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, true)->lowering() ==
          both->bounded_lowering());
    CHECK(&rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, false)->lowering() == &both->lowered());
}

TEST_CASE("deferred and eager draws select the same program on random constants, layouts and vertex bytes") {
    const auto both = bounded_snapshot(true);
    const auto& bound = both->lowered().constants;
    Random rng{0xFEED5};
    const rhi::AttribType types[] = {rhi::AttribType::Float1, rhi::AttribType::Float2, rhi::AttribType::Float3,
                                     rhi::AttribType::Float4, rhi::AttribType::UByte4Norm};
    size_t bounded_draws = 0, strict_draws = 0, constant_rejections = 0;
    for (int round = 0; round < 3000; ++round) {
        float constants[192][4];
        // Everything bounded and random, except what a round injects: into a bound row (must decide) or into a row
        // the program does not bind (must not matter).
        for (auto& row : constants)
            for (float& lane : row) lane = float(int(rng.below(4001)) - 2000) * 1.7f;
        const uint32_t pick = rng.below(5);
        if (pick == 1 || pick == 2) {
            constants[bound[rng.below(uint32_t(bound.size()))]][rng.below(4)] =
                from_bits(kInteresting[rng.below(uint32_t(std::size(kInteresting)))]);
        } else if (pick == 3) {
            size_t row = rng.below(192);
            while (std::find(bound.begin(), bound.end(), row) != bound.end()) row = rng.below(192);
            constants[row][rng.below(4)] = from_bits(kInteresting[rng.below(uint32_t(std::size(kInteresting)))]);
        }
        bool constants_ok = true;
        for (const auto slot : bound) constants_ok &= xshader::vertex_values_bounded(constants[slot], 4);
        // A layout and vertices, with an exceptional value in a float lane about a third of the time.
        rhi::VertexLayout layout;
        layout.stride = uint16_t(4 * (1 + rng.below(12)));
        layout.count = uint8_t(1 + rng.below(3));
        for (size_t i = 0; i < layout.count; ++i) {
            auto type = types[rng.below(5)];
            size_t size = type == rhi::AttribType::UByte4Norm ? 4 : (size_t(type) + 1) * 4;
            if (size > layout.stride) { type = rhi::AttribType::UByte4Norm; size = 4; }
            layout.attributes[i] = {rhi::AttribSlot(i), type,
                                    uint16_t(4 * rng.below(uint32_t((layout.stride - size) / 4 + 1)))};
        }
        const size_t vertex_count = rng.below(30);
        std::vector<uint8_t> bytes(vertex_count * layout.stride + 16, 0xFF);
        for (size_t v = 0; v < vertex_count; ++v)
            for (size_t i = 0; i < layout.count; ++i) {
                const auto& a = layout.attributes[i];
                if (a.type == rhi::AttribType::UByte4Norm) continue;
                for (size_t lane = 0; lane <= size_t(a.type); ++lane) {
                    const float value = float(int(rng.below(2001)) - 1000) * 0.37f;
                    std::memcpy(&bytes[v * layout.stride + a.offset + lane * 4], &value, 4);
                }
            }
        if (vertex_count && rng.below(3) == 0) {
            const auto& a = layout.attributes[rng.below(layout.count)];
            if (a.type != rhi::AttribType::UByte4Norm) {
                const uint32_t bits = kInteresting[rng.below(uint32_t(std::size(kInteresting)))];
                std::memcpy(&bytes[rng.below(uint32_t(vertex_count)) * layout.stride + a.offset +
                                   rng.below(uint32_t(a.type) + 1) * 4], &bits, 4);
            }
        }
        const bool attributes_ok = oracle_bounded(bytes.data(), vertex_count, layout);
        std::string reason;
        const auto eager = rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, attributes_ok);
        auto deferred = rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason);
        REQUIRE(bool(eager)); REQUIRE(bool(deferred));
        const bool expect_bounded = constants_ok && attributes_ok;
        CAPTURE(round);
        CHECK((&eager->lowering() == both->bounded_lowering()) == expect_bounded);
        CHECK((&deferred->resolve_lowering(bytes.data(), vertex_count, layout) == both->bounded_lowering()) ==
              expect_bounded);
        // The gxm renderer's order: the run copied into a slot with the proof in the same pass, then the decision from
        // that verdict (VertexDrawData::resolve_lowering_proved), which still checks the constants itself.
        auto proved = rhi::VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason);
        REQUIRE(bool(proved));
        CHECK(proved->lowering_pending());
        std::vector<uint8_t> slot(bytes.size());
        const bool verdict = rhi::VertexBoundsScan(layout).copy_bounded(slot.data(), bytes.data(), bytes.size(),
                                                                       vertex_count);
        CHECK(verdict == attributes_ok);
        CHECK((&proved->resolve_lowering_proved(verdict) == both->bounded_lowering()) == expect_bounded);
        CHECK_FALSE(proved->lowering_pending());
        CHECK(slot == bytes);
        // The rows are owned bit for bit whatever their value, NaN payloads included.
        for (size_t i = 0; i < bound.size(); ++i)
            CHECK(std::memcmp(deferred->constants()[i].data(), constants[bound[i]], 16) == 0);
        (expect_bounded ? bounded_draws : strict_draws) += 1;
        constant_rejections += !constants_ok;
    }
    CHECK(bounded_draws > 500);
    CHECK(strict_draws > 500);
    CHECK(constant_rejections > 300);
}

// ---- copy_bounded: the gxm renderer's copy of a deferred draw's vertex run, with the proof in the same pass ----

namespace {
// A random layout like the scan tests': mostly 4-byte aligned, some odd strides and offsets (the run path), every
// attribute type. A layout with no attribute left is returned with count 0.
rhi::VertexLayout random_layout(Random& rng) {
    const rhi::AttribType types[] = {rhi::AttribType::Float1, rhi::AttribType::Float2, rhi::AttribType::Float3,
                                     rhi::AttribType::Float4, rhi::AttribType::UByte4Norm};
    rhi::VertexLayout layout;
    const bool aligned = rng.below(4) != 0;
    layout.stride = uint16_t(aligned ? 4 * (1 + rng.below(36)) : 3 + rng.below(150));
    layout.count = uint8_t(1 + rng.below(8));
    for (size_t i = 0; i < layout.count; ++i) {
        auto type = types[rng.below(5)];
        const size_t size = type == rhi::AttribType::UByte4Norm ? 4 : (size_t(type) + 1) * 4;
        if (size > layout.stride) { layout.count = uint8_t(i); break; }
        size_t offset = rng.below(uint32_t(layout.stride - size + 1));
        if (aligned) offset &= ~size_t(3);
        layout.attributes[i] = {rhi::AttribSlot(i), type, uint16_t(offset)};
    }
    return layout;
}
} // namespace

TEST_CASE("copy_bounded copies every byte and decides what bounded decides, over random layouts, runs and values") {
    // Each round: a layout, `count` vertices to prove and `bytes` to copy (shorter than the vertices, equal, or longer
    // and not a whole number of words), a source at any alignment and a destination between guard bytes. Float lanes
    // hold bounded values; about two rounds in three put one of the deciding values (NaN, infinity, +-2^24 and their
    // neighbours, -0, subnormals) at a random lane of a random vertex, or past the last vertex where it must not count.
    Random rng{0xC0B1E5};
    size_t bounded_cases = 0, unbounded_cases = 0, word_path = 0, short_copies = 0, long_copies = 0;
    for (int round = 0; round < 6000; ++round) {
        const rhi::VertexLayout layout = random_layout(rng);
        const size_t count = rng.below(70);
        const size_t proved = count * layout.stride;
        size_t bytes = proved;
        switch (rng.below(4)) {
            case 0: bytes = proved > 0 ? rng.below(uint32_t(proved)) : 0; break;   // the proof reads past the copy
            case 1: bytes = proved + 1 + rng.below(100); break;                   // the copy runs past the proof
            default: break;
        }
        short_copies += bytes < proved;
        long_copies += bytes > proved;
        const size_t extent = std::max(bytes, proved);
        const size_t misalign = rng.below(16);
        std::vector<uint8_t> source(misalign + extent + 4);
        for (auto& byte : source) byte = uint8_t(rng.next());
        uint8_t* vertices = source.data() + misalign;
        for (size_t v = 0; v < count; ++v)
            for (size_t i = 0; i < layout.count; ++i) {
                const auto& a = layout.attributes[i];
                if (a.type == rhi::AttribType::UByte4Norm) continue;
                for (size_t lane = 0; lane <= size_t(a.type); ++lane) {
                    const size_t at = v * layout.stride + a.offset + lane * 4;
                    const float value = float(int(rng.below(2001)) - 1000) * 0.37f;
                    if (at + 4 <= extent) std::memcpy(vertices + at, &value, 4);
                }
            }
        if (rng.below(3) != 0 && layout.count) {
            const uint32_t bits = kInteresting[rng.below(uint32_t(std::size(kInteresting)))];
            const auto& a = layout.attributes[rng.below(layout.count)];
            const size_t v = rng.below(uint32_t(count + 2));   // count and count + 1 lie past the proof
            const size_t at = v * layout.stride + a.offset +
                              (a.type == rhi::AttribType::UByte4Norm ? 0 : rng.below(uint32_t(a.type) + 1) * 4);
            if (at + 4 <= extent) std::memcpy(vertices + at, &bits, 4);
        }
        std::vector<uint8_t> destination(bytes + 64, 0xA5);
        const rhi::VertexBoundsScan scan(layout);
        word_path += scan.word_masked();
        const bool expected = oracle_bounded(vertices, count, layout);
        CAPTURE(round); CAPTURE(layout.stride); CAPTURE(int(layout.count)); CAPTURE(count); CAPTURE(bytes);
        CHECK(scan.copy_bounded(destination.data() + 32, vertices, bytes, count) == expected);
        CHECK(std::memcmp(destination.data() + 32, vertices, bytes) == 0);
        bool guards_intact = true;
        for (size_t i = 0; i < 32; ++i) guards_intact &= destination[i] == 0xA5 && destination[32 + bytes + i] == 0xA5;
        CHECK(guards_intact);
        (expected ? bounded_cases : unbounded_cases) += 1;
    }
    CHECK(bounded_cases > 500);
    CHECK(unbounded_cases > 500);
    CHECK(word_path > 2000);
    CHECK(short_copies > 500);
    CHECK(long_copies > 500);
}

TEST_CASE("copy_bounded finds one unbounded word at every position of a run, for every word-path stride") {
    // Strides of 1 to 32 words, each with float lanes on a fixed random subset of its words, 9 vertices: one NaN at
    // word w of the run must decide "not bounded" exactly when word w mod k is a float lane. Every position of the
    // repeating lane pattern, every place in a 64-byte step and the words after the last whole 16 bytes are covered.
    Random rng{0x5EED};
    for (uint16_t k = 1; k <= 32; ++k) {
        rhi::VertexLayout layout;
        layout.stride = uint16_t(4 * k);
        uint32_t float_words = 0;
        for (uint16_t word = 0; word < k && layout.count < 8; ++word) {
            if (rng.below(2) == 0) continue;
            layout.attributes[layout.count] = {rhi::AttribSlot(layout.count), rhi::AttribType::Float1,
                                               uint16_t(word * 4)};
            ++layout.count;
            float_words |= uint32_t(1) << word;
        }
        if (!layout.count) {   // at least one float lane
            layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float1, 0};
            layout.count = 1;
            float_words = 1;
        }
        const rhi::VertexBoundsScan scan(layout);
        REQUIRE(scan.word_masked());
        const size_t count = 9, words = count * k;
        std::vector<uint32_t> run(words, 0x3F800000u);   // 1.0 everywhere, padding words included
        std::vector<uint8_t> destination(words * 4);
        for (size_t w = 0; w < words; ++w) {
            run[w] = 0x7FC00000u;   // a NaN
            const bool expected = (float_words >> (w % k) & 1) == 0;
            const auto* bytes = reinterpret_cast<const uint8_t*>(run.data());
            CAPTURE(k); CAPTURE(w);
            CHECK(scan.copy_bounded(destination.data(), bytes, words * 4, count) == expected);
            CHECK(std::memcmp(destination.data(), bytes, words * 4) == 0);
            // The same word with the copy cut short at a random point: still found where it lies.
            const size_t cut = rng.below(uint32_t(words * 4 + 1));
            CHECK(scan.copy_bounded(destination.data(), bytes, cut, count) == expected);
            run[w] = 0x3F800000u;
        }
    }
}

TEST_CASE("copy_run copies exactly the bytes asked for, at any alignment and length") {
    Random rng{0xC0DE};
    for (size_t length = 0; length < 300; ++length)
        for (size_t from = 0; from < 4; ++from) {
            std::vector<uint8_t> source(length + 8), destination(length + 72, 0x5A);
            for (auto& byte : source) byte = uint8_t(rng.next());
            const size_t to = 32 + rng.below(16);
            rhi::copy_run(destination.data() + to, source.data() + from, length);
            CAPTURE(length); CAPTURE(from);
            CHECK(std::memcmp(destination.data() + to, source.data() + from, length) == 0);
            bool untouched = true;
            for (size_t i = 0; i < to; ++i) untouched &= destination[i] == 0x5A;
            for (size_t i = to + length; i < destination.size(); ++i) untouched &= destination[i] == 0x5A;
            CHECK(untouched);
        }
}
