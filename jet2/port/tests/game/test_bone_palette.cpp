// The loops over a skeleton's bones that jet2/port/game/bone_patches.py replaces leave what the game's own leave: the
// constant registers, g_shaderConstants, the matrix stack and its top. Each loop's text, before and after, is written by
// test_bone_palette.py into loops.inc and run here over the same stubs and the same random bones.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>
#include <vector>

typedef unsigned int UINT;
struct ProgressMatrix {
    float m[16];
};

static float g_stack[4][16];
static float * g_top;
static void LoadMatrix(float * m) { memmove(g_top, m, 64); }
static void PushMatrix() {
    memcpy(g_top + 16, g_top, 64);
    g_top += 16;
}
static void PopMatrix() { g_top -= 16; }

float g_shaderConstants[16];
static float g_registers[192][4];
static unsigned g_palettes;

// D3DDevice_SetVertexShaderConstant: an index outside the registers sets nothing, a count past the end is cut.
static void set_registers(int32_t index, const float * data, uint32_t count) {
    if (index < -96 || index >= 96) return;
    if (count > static_cast<uint32_t>(96 - index)) count = static_cast<uint32_t>(96 - index);
    memcpy(g_registers[index + 96], data, count * 16);
}

void jet2_transposed_copy(float * out, const float * in) {
    float turned[16];
    for (int row = 0; row < 4; row++)
        for (int column = 0; column < 4; column++) memcpy(&turned[row * 4 + column], &in[column * 4 + row], 4);
    memcpy(out, turned, 64);
}

// What the call engine's suite holds jet2_SetBonePalette to (tests/calls/test_bone_palette.cpp).
extern "C" void jet2_SetBonePalette(int32_t first, const float * matrices, uint32_t count) {
    g_palettes++;
    for (uint32_t bone = 0; bone < count; bone++) {
        float turned[16];
        jet2_transposed_copy(turned, matrices + bone * 16);
        set_registers(first + static_cast<int32_t>(bone) * 4, turned, 4);
    }
}

// CVertexShader::SetShaderConstant's mode 2: the current matrix transposed, through g_shaderConstants.
struct Context {
    void SetShaderConstant(int reg, const void * data, unsigned mode) {
        if (data != nullptr || mode != 2) abort();
        jet2_transposed_copy(g_shaderConstants, g_top);
        set_registers(reg, g_shaderConstants, 4);
    }
};

struct Owner {
    UINT matrixCount;
    ProgressMatrix * matrices;
    Owner * model;
};

#include "../../game/bone_palette.h"
#include "loops.inc"

namespace {

struct State {
    float registers[192][4];
    float shaderConstants[16];
    float stack[4][16];
    ptrdiff_t top;
};

void fill(std::mt19937 & random, float * out, size_t floats) {
    for (size_t i = 0; i < floats; i++) {
        const uint32_t bits = random();
        memcpy(&out[i], &bits, 4);
    }
}

// Runs one loop on bones and state made from `seed`, and returns what it leaves.
template <class Loop>
State run(unsigned seed, UINT count) {
    std::mt19937 random(seed);
    std::vector<ProgressMatrix> own(count + 1), others(count + 1), given(count + 1), models(count + 1);
    for (std::vector<ProgressMatrix> * bones : {&own, &others, &given, &models})
        fill(random, (*bones)[0].m, bones->size() * 16);
    fill(random, &g_registers[0][0], 192 * 4);
    fill(random, &g_stack[0][0], 4 * 16);
    fill(random, g_shaderConstants, 16);
    g_top = g_stack[1];
    Owner model{count, models.data(), nullptr};
    Owner other{0, others.data(), nullptr};
    Loop loop;
    loop.matrixCount = count;
    loop.matrices = own.data();
    loop.model = &model;
    Context context;
    loop.run(&other, &context, &context, given.data());
    State state;
    memcpy(state.registers, g_registers, sizeof state.registers);
    memcpy(state.shaderConstants, g_shaderConstants, sizeof state.shaderConstants);
    memcpy(state.stack, g_stack, sizeof state.stack);
    state.top = g_top - g_stack[0];
    return state;
}

int failures;

template <class Original, class Patched>
void compare(int loop) {
    for (UINT count : {0u, 1u, 2u, 3u, 21u, 22u, 30u}) {
        const unsigned seed = 1000u * static_cast<unsigned>(loop) + count;
        const State original = run<Original>(seed, count);
        g_palettes = 0;
        const State patched = run<Patched>(seed, count);
        const bool same = memcmp(original.registers, patched.registers, sizeof original.registers) == 0 &&
                          memcmp(original.shaderConstants, patched.shaderConstants, 64) == 0 &&
                          memcmp(original.stack, patched.stack, sizeof original.stack) == 0 && original.top == patched.top;
        if (!same || g_palettes != (count != 0 ? 1u : 0u)) {
            printf("loop %d, %u bones: %s, %u palette calls\n", loop, count, same ? "same state" : "state differs",
                   g_palettes);
            failures++;
        }
    }
}

}  // namespace

int main() {
    int loops = 0;
#define COMPARE(index) compare<original##index, patched##index>(index), loops++;
    FOR_EACH_LOOP(COMPARE)
    printf("bone palette: %d loops, %d failures\n", loops, failures);
    return failures != 0;
}
