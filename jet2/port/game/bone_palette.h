// jet2/port/game: the constants of a skeleton's bones in one call (spec m31i).
//
// The game sends them in loops
//     for (i = 0; i < count; i++) { LoadMatrix(matrices[i].m); context->SetShaderConstant(i * 4 + 11, NULL, 2); }
// so each bone goes through a virtual call, a transposed copy into g_shaderConstants, D3DDevice_SetVertexShaderConstant
// and the device layer's own compare and copy. bone_patches.py replaces each such loop with jet2_bone_constants(), which
// leaves what the loop leaves: the last bone in the current matrix and, transposed, in g_shaderConstants, and every bone
// transposed in the registers from 11 on (calls/entry_points.h's jet2_SetBonePalette). The context is not needed: mode
// 2 of CVertexShader::SetShaderConstant (MUSASHI/MGameGL.cpp) reads nothing of its object.
//
// Include it after the game's headers: it calls LoadMatrix.
#pragma once

#include <stdint.h>

extern float g_shaderConstants[16];                          // MUSASHI/DeviceLights.cpp
void jet2_transposed_copy(float * out, const float * in);    // jet2/port/engine/GameLoops.cpp
extern "C" void jet2_SetBonePalette(int32_t first, const float * matrices, uint32_t count);

template <class Matrix>
__attribute__((always_inline)) inline void jet2_bone_constants(Matrix * matrices, unsigned count) {
    static_assert(sizeof(Matrix) == 16 * sizeof(float), "the bones' matrices lie one after another");
    if (count == 0) return;
    LoadMatrix(matrices[count - 1].m);
    jet2_transposed_copy(g_shaderConstants, matrices[count - 1].m);
    jet2_SetBonePalette(11, matrices[0].m, count);
}
