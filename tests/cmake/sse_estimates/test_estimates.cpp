#include <game/float4.h>
#include <xmmintrin.h>
#include <cstdio>

uint32_t bits(float x) { uint32_t result; std::memcpy(&result, &x, sizeof result); return result; }
int main() {
    uint32_t state = 0x9e3779b9u;
    for (unsigned sample = 0; sample < 250000; ++sample) {
        float values[4];
        for (float& value : values) {
            state = state * 1664525u + 1013904223u;
            std::memcpy(&value, &state, sizeof value);
        }
        float reciprocal[4], root[4], expected_reciprocal[4], expected_root[4];
        game::Float4::load(values).reciprocal_estimate().store(reciprocal);
        game::Float4::load(values).rsqrt_estimate().store(root);
        _mm_storeu_ps(expected_reciprocal, _mm_rcp_ps(_mm_loadu_ps(values)));
        _mm_storeu_ps(expected_root, _mm_rsqrt_ps(_mm_loadu_ps(values)));
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (bits(reciprocal[lane]) != bits(expected_reciprocal[lane]) ||
                bits(root[lane]) != bits(expected_root[lane]) ||
                bits(game::reciprocal_estimate(values[lane])) != bits(expected_reciprocal[lane]) ||
                bits(game::rsqrt_estimate(values[lane])) != bits(expected_root[lane])) {
                std::fprintf(stderr, "profiled Float4 differs from SSE at input %08x\n", bits(values[lane]));
                return 1;
            }
        }
    }
    return 0;
}
