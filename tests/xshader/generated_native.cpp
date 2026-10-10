// Generated only from tests/xshader/native_fixtures.h; no game code.
#include <xshader/native_vertex.h>
#include <xshader/vertex_math.h>
namespace xshader {
namespace {
void nv_fixture_0(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = in.v[0][0];
        [[maybe_unused]] const float nv_s0_m1 = in.v[0][1];
        [[maybe_unused]] const float nv_s0_m2 = in.v[0][2];
        [[maybe_unused]] const float nv_s0_m3 = in.v[0][3];
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_1(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = detail::mul0(in.v[0][0], constants[96][0]);
        [[maybe_unused]] const float nv_s0_m1 = detail::mul0(in.v[0][1], constants[96][1]);
        [[maybe_unused]] const float nv_s0_m2 = detail::mul0(in.v[0][2], constants[96][2]);
        [[maybe_unused]] const float nv_s0_m3 = detail::mul0(in.v[0][3], constants[96][3]);
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_2(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = in.v[0][0] + 0.0f;
        [[maybe_unused]] const float nv_s0_m1 = in.v[0][1] + 0.0f;
        [[maybe_unused]] const float nv_s0_m2 = in.v[0][2] + 0.0f;
        [[maybe_unused]] const float nv_s0_m3 = in.v[0][3] + 1.0f;
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_3(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = detail::mul0(in.v[0][0], constants[96][0]) + 0.0f;
        [[maybe_unused]] const float nv_s0_m1 = detail::mul0(in.v[0][1], constants[96][1]) + 0.0f;
        [[maybe_unused]] const float nv_s0_m2 = detail::mul0(in.v[0][2], constants[96][2]) + 0.0f;
        [[maybe_unused]] const float nv_s0_m3 = detail::mul0(in.v[0][3], constants[96][3]) + 1.0f;
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_4(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] float nv_s0_dot = detail::mul0(in.v[0][0], constants[96][0]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][1], constants[96][1]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][2], constants[96][2]);
        out.pos[0] = nv_s0_dot;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_dot;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_dot;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_dot;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_5(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] float nv_s0_dot = detail::mul0(in.v[0][0], constants[96][0]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][1], constants[96][1]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][2], constants[96][2]);
        nv_s0_dot = nv_s0_dot + constants[96][3];
        out.pos[0] = nv_s0_dot;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_dot;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_dot;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_dot;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_6(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] float nv_s0_dot = detail::mul0(in.v[0][0], constants[96][0]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][1], constants[96][1]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][2], constants[96][2]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][3], constants[96][3]);
        out.pos[0] = nv_s0_dot;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_dot;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_dot;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_dot;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_7(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m1 = detail::mul0(in.v[0][1], constants[96][1]);
        [[maybe_unused]] const float nv_s0_m2 = in.v[0][2];
        [[maybe_unused]] const float nv_s0_m3 = constants[96][3];
        out.pos[0] = 1.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_8(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = detail::minimum(in.v[0][0], constants[96][0]);
        [[maybe_unused]] const float nv_s0_m1 = detail::minimum(in.v[0][1], constants[96][1]);
        [[maybe_unused]] const float nv_s0_m2 = detail::minimum(in.v[0][2], constants[96][2]);
        [[maybe_unused]] const float nv_s0_m3 = detail::minimum(in.v[0][3], constants[96][3]);
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_9(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = detail::maximum(in.v[0][0], constants[96][0]);
        [[maybe_unused]] const float nv_s0_m1 = detail::maximum(in.v[0][1], constants[96][1]);
        [[maybe_unused]] const float nv_s0_m2 = detail::maximum(in.v[0][2], constants[96][2]);
        [[maybe_unused]] const float nv_s0_m3 = detail::maximum(in.v[0][3], constants[96][3]);
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_10(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = in.v[0][0] < constants[96][0] ? 1.0f : 0.0f;
        [[maybe_unused]] const float nv_s0_m1 = in.v[0][1] < constants[96][1] ? 1.0f : 0.0f;
        [[maybe_unused]] const float nv_s0_m2 = in.v[0][2] < constants[96][2] ? 1.0f : 0.0f;
        [[maybe_unused]] const float nv_s0_m3 = in.v[0][3] < constants[96][3] ? 1.0f : 0.0f;
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_11(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = in.v[0][0] >= constants[96][0] ? 1.0f : 0.0f;
        [[maybe_unused]] const float nv_s0_m1 = in.v[0][1] >= constants[96][1] ? 1.0f : 0.0f;
        [[maybe_unused]] const float nv_s0_m2 = in.v[0][2] >= constants[96][2] ? 1.0f : 0.0f;
        [[maybe_unused]] const float nv_s0_m3 = in.v[0][3] >= constants[96][3] ? 1.0f : 0.0f;
        out.pos[0] = nv_s0_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s0_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_12(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_i0 = -(in.v[0][3]);
        [[maybe_unused]] const float nv_s0_i1 = -(in.v[0][2]);
        [[maybe_unused]] const float nv_s0_i2 = -(in.v[0][1]);
        [[maybe_unused]] const float nv_s0_i3 = -(in.v[0][0]);
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_i0;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_i1;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_i2;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_i3;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_13(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_i = 1.0f / (-(in.v[0][3]));
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_i;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_i;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_i;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_i;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_14(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_i = detail::clamp_away_zero_inf(1.0f / (-(in.v[0][3])));
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_i;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_i;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_i;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_i;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_15(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_i = detail::reciprocal_square_root(-(in.v[0][3]));
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_i;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_i;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_i;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_i;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_16(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const auto nv_s0_coefficients = detail::exponential_coefficients(-(in.v[0][3]));
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_coefficients[0];
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_coefficients[1];
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_coefficients[2];
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_coefficients[3];
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_17(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const auto nv_s0_coefficients = detail::logarithm_coefficients(-(in.v[0][3]));
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_coefficients[0];
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_coefficients[1];
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_coefficients[2];
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_coefficients[3];
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_18(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const auto nv_s0_coefficients = detail::light_coefficients(-(in.v[0][3]), -(in.v[0][2]), -(in.v[0][0]));
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s0_coefficients[0];
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = 0.0f;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s0_coefficients[1];
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = nv_s0_coefficients[2];
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = 1.0f;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = nv_s0_coefficients[3];
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_19(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = in.v[0][0];
        [[maybe_unused]] const float nv_s0_m1 = in.v[0][1];
        [[maybe_unused]] const float nv_s0_m2 = in.v[0][2];
        [[maybe_unused]] const float nv_s0_m3 = in.v[0][3];
        [[maybe_unused]] const float nv_s1_m0 = detail::mul0(nv_s0_m3, constants[97][0]) + nv_s0_m0;
        [[maybe_unused]] const float nv_s1_m1 = detail::mul0(nv_s0_m2, constants[97][1]) + nv_s0_m1;
        [[maybe_unused]] const float nv_s1_m2 = detail::mul0(nv_s0_m1, constants[97][2]) + nv_s0_m2;
        [[maybe_unused]] const float nv_s1_m3 = detail::mul0(nv_s0_m0, constants[97][3]) + nv_s0_m3;
        [[maybe_unused]] const float nv_s1_i0 = nv_s0_m0;
        [[maybe_unused]] const float nv_s1_i1 = nv_s0_m1;
        [[maybe_unused]] const float nv_s1_i2 = nv_s0_m2;
        [[maybe_unused]] const float nv_s1_i3 = nv_s0_m3;
        [[maybe_unused]] const float nv_s2_m0 = nv_s1_i0;
        [[maybe_unused]] const float nv_s2_m1 = nv_s1_i1;
        [[maybe_unused]] const float nv_s2_m2 = nv_s1_i2;
        [[maybe_unused]] const float nv_s2_m3 = nv_s1_i3;
        out.pos[0] = nv_s2_m0;
        out.d0[0] = detail::colour_channel(nv_s1_m0);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s2_m1;
        out.d0[1] = detail::colour_channel(nv_s1_m1);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s2_m2;
        out.d0[2] = detail::colour_channel(nv_s1_m2);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s2_m3;
        out.d0[3] = detail::colour_channel(nv_s1_m3);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_20(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const int nv_s0_a0 = detail::address_register(in.v[0][1]);
        [[maybe_unused]] const float nv_s1_i0 = detail::native_constant(constants, nv_s0_a0 + 96, 0);
        [[maybe_unused]] const float nv_s1_i1 = detail::native_constant(constants, nv_s0_a0 + 96, 1);
        [[maybe_unused]] const float nv_s1_i2 = detail::native_constant(constants, nv_s0_a0 + 96, 2);
        [[maybe_unused]] const float nv_s1_i3 = detail::native_constant(constants, nv_s0_a0 + 96, 3);
        [[maybe_unused]] const int nv_s1_a0 = detail::address_register(in.v[0][0]);
        [[maybe_unused]] const float nv_s2_m0 = detail::native_constant(constants, nv_s1_a0 + 96, 0);
        [[maybe_unused]] const float nv_s2_m1 = detail::native_constant(constants, nv_s1_a0 + 96, 1);
        [[maybe_unused]] const float nv_s2_m2 = detail::native_constant(constants, nv_s1_a0 + 96, 2);
        [[maybe_unused]] const float nv_s2_m3 = detail::native_constant(constants, nv_s1_a0 + 96, 3);
        out.pos[0] = nv_s2_m0;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = 0.0f;
        out.t[1][0] = nv_s1_i0;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s2_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s2_m2;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s2_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = 0.0f;
    }
}
void nv_fixture_21(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] const float nv_s0_m0 = -(in.v[0][2]);
        [[maybe_unused]] const float nv_s0_m1 = -(in.v[0][0]);
        [[maybe_unused]] const float nv_s0_m2 = -(in.v[0][3]);
        [[maybe_unused]] const float nv_s0_m3 = -(in.v[0][1]);
        [[maybe_unused]] const float nv_s1_i0 = nv_s0_m1;
        [[maybe_unused]] const float nv_s1_i1 = nv_s0_m1;
        [[maybe_unused]] const float nv_s1_i2 = nv_s0_m1;
        [[maybe_unused]] const float nv_s1_i3 = nv_s0_m1;
        [[maybe_unused]] const float nv_s2_m0 = 0.0f;
        [[maybe_unused]] const float nv_s2_m1 = nv_s0_m1;
        [[maybe_unused]] const float nv_s2_m2 = 0.0f;
        [[maybe_unused]] const float nv_s2_m3 = nv_s0_m3;
        [[maybe_unused]] const float nv_s3_m0 = 0.0f;
        [[maybe_unused]] const float nv_s3_m1 = nv_s0_m1;
        [[maybe_unused]] const float nv_s3_m2 = 0.0f;
        [[maybe_unused]] const float nv_s3_m3 = nv_s0_m3;
        out.pos[0] = 0.0f;
        out.d0[0] = detail::colour_channel(0.0f);
        out.d1[0] = detail::colour_channel(nv_s2_m0);
        out.t[0][0] = 0.0f;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s0_m1;
        out.d0[1] = detail::colour_channel(0.0f);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = 0.0f;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = nv_s3_m1;
        out.pos[2] = 0.0f;
        out.d0[2] = detail::colour_channel(0.0f);
        out.d1[2] = detail::colour_channel(nv_s2_m2);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s0_m3;
        out.d0[3] = detail::colour_channel(1.0f);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = nv_s1_i0;
    }
}
void nv_fixture_22(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {
    (void)constants;
    for (size_t vertex = 0; vertex < count; ++vertex) {
        [[maybe_unused]] const auto& in = inputs[vertex];
        auto& out = outputs[vertex];
        [[maybe_unused]] float nv_s0_dot = detail::mul0(in.v[0][0], constants[107][0]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][1], constants[107][1]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][2], constants[107][2]);
        nv_s0_dot = nv_s0_dot + detail::mul0(in.v[0][3], constants[107][3]);
        [[maybe_unused]] float nv_s1_dot = detail::mul0(in.v[0][0], constants[108][0]);
        nv_s1_dot = nv_s1_dot + detail::mul0(in.v[0][1], constants[108][1]);
        nv_s1_dot = nv_s1_dot + detail::mul0(in.v[0][2], constants[108][2]);
        nv_s1_dot = nv_s1_dot + detail::mul0(in.v[0][3], constants[108][3]);
        [[maybe_unused]] float nv_s2_dot = detail::mul0(in.v[0][0], constants[109][0]);
        nv_s2_dot = nv_s2_dot + detail::mul0(in.v[0][1], constants[109][1]);
        nv_s2_dot = nv_s2_dot + detail::mul0(in.v[0][2], constants[109][2]);
        nv_s2_dot = nv_s2_dot + detail::mul0(in.v[0][3], constants[109][3]);
        [[maybe_unused]] float nv_s3_dot = detail::mul0(in.v[0][0], constants[110][0]);
        nv_s3_dot = nv_s3_dot + detail::mul0(in.v[0][1], constants[110][1]);
        nv_s3_dot = nv_s3_dot + detail::mul0(in.v[0][2], constants[110][2]);
        nv_s3_dot = nv_s3_dot + detail::mul0(in.v[0][3], constants[110][3]);
        [[maybe_unused]] const float nv_s3_i0 = nv_s2_dot;
        [[maybe_unused]] const float nv_s3_i1 = nv_s2_dot;
        [[maybe_unused]] const float nv_s3_i2 = nv_s2_dot;
        [[maybe_unused]] const float nv_s3_i3 = nv_s2_dot;
        [[maybe_unused]] const float nv_s4_m0 = constants[97][0];
        [[maybe_unused]] const float nv_s4_m1 = constants[97][1];
        [[maybe_unused]] const float nv_s4_m2 = constants[97][2];
        [[maybe_unused]] const float nv_s4_m3 = constants[97][3];
        [[maybe_unused]] const float nv_s5_m0 = in.v[2][0];
        [[maybe_unused]] const float nv_s5_m1 = in.v[2][1];
        [[maybe_unused]] const float nv_s5_m2 = in.v[2][2];
        [[maybe_unused]] const float nv_s5_m3 = in.v[2][3];
        [[maybe_unused]] float nv_s6_dot = detail::mul0(nv_s0_dot, constants[103][0]);
        nv_s6_dot = nv_s6_dot + detail::mul0(nv_s1_dot, constants[103][1]);
        nv_s6_dot = nv_s6_dot + detail::mul0(nv_s2_dot, constants[103][2]);
        nv_s6_dot = nv_s6_dot + detail::mul0(nv_s3_dot, constants[103][3]);
        [[maybe_unused]] float nv_s7_dot = detail::mul0(nv_s0_dot, constants[104][0]);
        nv_s7_dot = nv_s7_dot + detail::mul0(nv_s1_dot, constants[104][1]);
        nv_s7_dot = nv_s7_dot + detail::mul0(nv_s2_dot, constants[104][2]);
        nv_s7_dot = nv_s7_dot + detail::mul0(nv_s3_dot, constants[104][3]);
        [[maybe_unused]] float nv_s8_dot = detail::mul0(nv_s0_dot, constants[105][0]);
        nv_s8_dot = nv_s8_dot + detail::mul0(nv_s1_dot, constants[105][1]);
        nv_s8_dot = nv_s8_dot + detail::mul0(nv_s2_dot, constants[105][2]);
        nv_s8_dot = nv_s8_dot + detail::mul0(nv_s3_dot, constants[105][3]);
        [[maybe_unused]] float nv_s9_dot = detail::mul0(nv_s0_dot, constants[106][0]);
        nv_s9_dot = nv_s9_dot + detail::mul0(nv_s1_dot, constants[106][1]);
        nv_s9_dot = nv_s9_dot + detail::mul0(nv_s2_dot, constants[106][2]);
        nv_s9_dot = nv_s9_dot + detail::mul0(nv_s3_dot, constants[106][3]);
        [[maybe_unused]] const float nv_s10_m0 = detail::mul0(nv_s6_dot, constants[58][0]);
        [[maybe_unused]] const float nv_s10_m1 = detail::mul0(nv_s7_dot, constants[58][1]);
        [[maybe_unused]] const float nv_s10_m2 = detail::mul0(nv_s8_dot, constants[58][2]);
        [[maybe_unused]] const float nv_s10_m3 = detail::mul0(nv_s9_dot, constants[58][3]);
        [[maybe_unused]] const float nv_s10_i = detail::clamp_away_zero_inf(1.0f / (nv_s9_dot));
        [[maybe_unused]] const float nv_s11_m0 = detail::mul0(nv_s10_m0, nv_s10_i) + constants[59][0];
        [[maybe_unused]] const float nv_s11_m1 = detail::mul0(nv_s10_m1, nv_s10_i) + constants[59][1];
        [[maybe_unused]] const float nv_s11_m2 = detail::mul0(nv_s10_m2, nv_s10_i) + constants[59][2];
        [[maybe_unused]] const float nv_s11_m3 = detail::mul0(nv_s9_dot, nv_s10_i) + constants[59][3];
        out.pos[0] = nv_s11_m0;
        out.d0[0] = detail::colour_channel(nv_s4_m0);
        out.d1[0] = detail::colour_channel(0.0f);
        out.t[0][0] = nv_s5_m0;
        out.t[1][0] = 0.0f;
        out.t[2][0] = 0.0f;
        out.t[3][0] = 0.0f;
        out.pos[1] = nv_s11_m1;
        out.d0[1] = detail::colour_channel(nv_s4_m1);
        out.d1[1] = detail::colour_channel(0.0f);
        out.t[0][1] = nv_s5_m1;
        out.t[1][1] = 0.0f;
        out.t[2][1] = 0.0f;
        out.t[3][1] = 0.0f;
        out.pos[2] = nv_s11_m2;
        out.d0[2] = detail::colour_channel(nv_s4_m2);
        out.d1[2] = detail::colour_channel(0.0f);
        out.t[0][2] = 0.0f;
        out.t[1][2] = 0.0f;
        out.t[2][2] = 0.0f;
        out.t[3][2] = 0.0f;
        out.pos[3] = nv_s9_dot;
        out.d0[3] = detail::colour_channel(nv_s4_m3);
        out.d1[3] = detail::colour_channel(1.0f);
        out.t[0][3] = 1.0f;
        out.t[1][3] = 1.0f;
        out.t[2][3] = 1.0f;
        out.t[3][3] = 1.0f;
        out.fog = nv_s3_i0;
    }
}
} // namespace
NativeVertexKernel native_fixture_kernel(size_t index) {
    static const NativeVertexKernel kernels[] = {
&nv_fixture_0,
&nv_fixture_1,
&nv_fixture_2,
&nv_fixture_3,
&nv_fixture_4,
&nv_fixture_5,
&nv_fixture_6,
&nv_fixture_7,
&nv_fixture_8,
&nv_fixture_9,
&nv_fixture_10,
&nv_fixture_11,
&nv_fixture_12,
&nv_fixture_13,
&nv_fixture_14,
&nv_fixture_15,
&nv_fixture_16,
&nv_fixture_17,
&nv_fixture_18,
&nv_fixture_19,
&nv_fixture_20,
&nv_fixture_21,
&nv_fixture_22,
};
return index < sizeof kernels / sizeof kernels[0] ? kernels[index] : nullptr;
}
} // namespace xshader
