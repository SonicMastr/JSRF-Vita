#include <doctest/doctest.h>
#include <xshader/native_vertex.h>
#include "instruction_builder.h"
#include "microcode_builder.h"
#include "native_fixtures.h"
#include <cmath>
#include <cstring>
#include <array>
#include <vector>
#include <limits>

namespace xshader { NativeVertexKernel native_fixture_kernel(size_t); }

using namespace xshader;
using namespace xshader_test::ops;

namespace {
void synthetic_kernel(const float (&)[192][4], const VertexIn*, size_t, VertexOut*) {}
uint32_t bits(float value) { uint32_t result; std::memcpy(&result, &value, sizeof result); return result; }
float from_bits(uint32_t value) { float result; std::memcpy(&result, &value, sizeof result); return result; }
void same(float actual, float expected) {
    if (std::isnan(expected)) CHECK(std::isnan(actual));
    else CHECK(bits(actual) == bits(expected));
}
void same(const VertexOut& actual, const VertexOut& expected) {
    for (size_t lane = 0; lane < 4; ++lane) {
        same(actual.pos[lane], expected.pos[lane]);
        same(actual.d0[lane], expected.d0[lane]);
        same(actual.d1[lane], expected.d1[lane]);
        for (size_t t = 0; t < 4; ++t) same(actual.t[t][lane], expected.t[t][lane]);
    }
    same(actual.fog, expected.fog);
}
}

TEST_CASE("native vertex registry compares every microcode word") {
    auto words = xshader_test::vs144_like_program();
    const NativeVertexEntry entry{words.data(), words.size(), &synthetic_kernel};
    auto copy = words;
    CHECK(match_native_vertex(&entry, 1, copy.data(), copy.size()) == &synthetic_kernel);
    for (size_t i = 0; i < copy.size(); ++i) {
        copy[i] ^= 1u;
        CHECK(match_native_vertex(&entry, 1, copy.data(), copy.size()) == nullptr);
        copy[i] ^= 1u;
    }
    CHECK(match_native_vertex(&entry, 1, copy.data(), copy.size() - 1) == nullptr);
    CHECK(match_native_vertex(&entry, 1, nullptr, copy.size()) == nullptr);
    CHECK(match_native_vertex(nullptr, 0, copy.data(), copy.size()) == nullptr);
    const NativeVertexEntry oversized{words.data(), std::numeric_limits<size_t>::max(), &synthetic_kernel};
    CHECK(match_native_vertex(&oversized, 1, copy.data(), oversized.word_count) == nullptr);
}

TEST_CASE("native vertex lowering rejects unsupported and malformed programs without partial code") {
    Program program{{mac_out(MacOp::Mov, Output::Pos, kXYZW, v(0))}};
    std::string source, reason;
    REQUIRE(build_native_vertex(program, "nv_synthetic_vertex", source, reason));
    CHECK_FALSE(source.empty());
    CHECK(reason.empty());
    program.code.push_back(ilu(static_cast<IluOp>(8), 0, 0, r(0)));
    CHECK_FALSE(build_native_vertex(program, "nv_synthetic_vertex", source, reason));
    CHECK(source.empty());
    CHECK(reason == "invalid vertex opcode");
    program.code.pop_back();
    program.code[0].a.swizzle[0] = 4;
    CHECK_FALSE(build_native_vertex(program, "nv_synthetic_vertex", source, reason));
    CHECK(source.empty());
    program.code[0].a.swizzle[0] = 0;
    CHECK_FALSE(build_native_vertex(program, "bad-name", source, reason));
    CHECK(source.empty());
    program.code[0].final = true;
    program.code.push_back(ilu(static_cast<IluOp>(8), 0, 0, r(0)));
    REQUIRE(build_native_vertex(program, "nv_synthetic_vertex", source, reason));
}

TEST_CASE("compiled native vertex kernels match the reference on whole programs") {
    const auto programs = xshader_test::native_fixtures();
    REQUIRE(programs.size() == 23);
    float constants[192][4];
    std::vector<VertexIn> inputs(97);
    std::vector<VertexOut> actual(inputs.size());
    uint32_t random = 0x87654321u;
    auto next = [&random] { random = random * 1664525u + 1013904223u; return random; };
    const std::array<uint32_t, 16> edges{{0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x00800000u,
        0x3F800000u, 0xBF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u,
        0x7FC12345u, 0x7F812345u, 0x447A0000u, 0xC47A0000u}};
    // Ordinary data, random IEEE patterns and aligned exceptional pairs. Each
    // run compares real compiled code, not merely the generated source text.
    for (size_t round = 0; round < 8; ++round) {
        for (auto& reg : constants)
            for (float& value : reg)
                value = round < 4 ? float(int32_t(next() >> 16) - 32768) / 8192.0f : from_bits(next());
        for (size_t vertex = 0; vertex < inputs.size(); ++vertex)
            for (auto& reg : inputs[vertex].v)
                for (size_t lane = 0; lane < 4; ++lane)
                    reg[lane] = round < 4 ? float(int32_t(next() >> 16) - 32768) / 8192.0f :
                                from_bits(vertex < edges.size() ? edges[(vertex + lane) % edges.size()] : next());
        for (size_t index = 0; index < programs.size(); ++index) {
            CAPTURE(round);
            CAPTURE(index);
            const auto kernel = native_fixture_kernel(index);
            REQUIRE(kernel != nullptr);
            kernel(constants, inputs.data(), inputs.size(), actual.data());
            for (size_t vertex = 0; vertex < inputs.size(); ++vertex) {
                VertexOut expected;
                REQUIRE(run(programs[index], constants, inputs[vertex], expected, nullptr));
                same(actual[vertex], expected);
            }
            const auto before = actual[0];
            kernel(constants, nullptr, 0, actual.data());
            same(actual[0], before);
        }
    }
    CHECK(native_fixture_kernel(programs.size()) == nullptr);
}
