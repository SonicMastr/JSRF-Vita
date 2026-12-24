// The transpose of a skeleton's matrices into the registers of its constants (jet2_SetBonePalette, entry_points.h).
// tests/game/test_bone_transpose.cpp runs the NEON branch over a model of the intrinsics.
#pragma once

#include <stdint.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace jet2::calls {

// The first `registers` registers of a row of bone matrices, each transposed: register r of a bone is column r of its
// matrix, as CVertexShader::SetShaderConstant's mode 2 sends it. Loads and stores only, so every bit is kept.
inline void transpose_bones(float* out, const float* matrices, uint32_t registers) {
    uint32_t done = 0;
#ifdef __ARM_NEON
    for (; done + 4 <= registers; done += 4) {
        const float32x4x4_t columns = vld4q_f32(matrices + done * 4);   // val[j]: every fourth float, so column j
        vst1q_f32(out + done * 4, columns.val[0]);
        vst1q_f32(out + done * 4 + 4, columns.val[1]);
        vst1q_f32(out + done * 4 + 8, columns.val[2]);
        vst1q_f32(out + done * 4 + 12, columns.val[3]);
    }
#endif
    for (uint32_t i = done * 4; i < registers * 4; i++)   // all of them on a PC, a cut last bone's rows on the Vita
        memcpy(out + i, matrices + (i / 16) * 16 + (i % 4) * 4 + (i % 16) / 4, sizeof(float));
}

}  // namespace jet2::calls
