#pragma once
#include <vitaGL.h>
#include <string>

namespace rhi::gles2 {
// Installed vitashark.h maps SAFE to O1. This profile rendered the complete
// smoke scene on the devkit with a larger compiler stack (Vita notes, 2026-10-09).
// Keep the other installed defaults; O3 with sufficient stack is still untested.
constexpr shark_opt kVitaShaderOptimization = SHARK_OPT_SAFE;
constexpr GLboolean kVitaShaderFastMath = GL_TRUE;
constexpr GLboolean kVitaShaderFastPrecision = GL_FALSE;
constexpr GLboolean kVitaShaderFastInt = GL_TRUE;
// Compiler settings affect binaries even with identical source and driver.
inline std::string vita_shader_compiler_identity() {
    return "shark O" + std::to_string(int(kVitaShaderOptimization)) +
           " fastmath=" + std::to_string(int(kVitaShaderFastMath)) +
           " fastprecision=" + std::to_string(int(kVitaShaderFastPrecision)) +
           " fastint=" + std::to_string(int(kVitaShaderFastInt));
}
}
