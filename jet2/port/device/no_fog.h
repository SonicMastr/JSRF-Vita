// The Fog setting's Off. Jet2 then draws with another pixel shader, one without fog. The Vita's shaders are all made
// beforehand (tools/jet2shaders), and not every shader with fog has its twin without among them: such a draw would come
// out black. So the shader stays the draw's, and its constants say that the fog begins further away than anything is
// drawn.
//
// This covers the fog the game sets for its stages, which goes by distance (MGameGL.cpp SetFogTable: linear, table mode
// 3) and the two exponential modes. In table mode 0 a vertex's own fog value is used, which no constant changes.
#pragma once

#include <stdint.h>
#include <string.h>

namespace jet2::device {

// The far plane is 5000 to 10000 units away (HostFarScale).
constexpr float kNoFogStart = 1e6f, kNoFogEnd = 2e6f;
// Small enough that an exponential factor is 1 at any distance drawn. Not 0: the squared mode takes the power of it.
constexpr float kNoFogDensity = 1e-9f;

// The words of RS_FOGSTART, RS_FOGEND and RS_FOGDENSITY that give no fog.
struct NoFog {
    uint32_t start, end, density;
};
inline NoFog no_fog() {
    const float values[3] = {kNoFogStart, kNoFogEnd, kNoFogDensity};
    NoFog words;
    memcpy(&words, values, sizeof words);
    return words;
}

}  // namespace jet2::device
