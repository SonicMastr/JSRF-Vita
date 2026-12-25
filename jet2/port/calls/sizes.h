// The sizes of Jet2's structures that the engine copies as bytes (from host/xd3d.h; sizes_check.cpp checks them against
// it). The engine does not know the structures themselves.
#pragma once

#include <stdint.h>

namespace jet2::calls {

constexpr uint32_t kLightBytes = 104;        // XLight: Type, three colours, position, direction, seven floats
constexpr uint32_t kMaterialBytes = 68;      // XMaterial: four colours and Power
constexpr uint32_t kViewportBytes = 24;      // XViewport: X, Y, Width, Height, MinZ, MaxZ
constexpr uint32_t kRectBytes = 16;          // XRect: x1, y1, x2, y2
constexpr uint32_t kMatrixBytes = 64;        // XMatrix: float m[4][4]
constexpr uint32_t kTransforms = 10;         // TS_MAX: the transform states 0..9
constexpr uint32_t kWorldState = 6;          // TS_WORLD: the matrix an object is drawn at
constexpr uint32_t kResourceCommonOffset = 0;   // XResource: Common, then Data (32 bits on the Vita), then Lock
constexpr uint32_t kResourceDataOffset = 4;
constexpr uint32_t kCommonRefcountMask = 0x0000FFFF;   // Common's reference count (spec M30-D14)
constexpr uint32_t kCommonCreated = 0x01000000;        // Common: the device layer made the resource and its memory

// D3DDevice_SetVertexShaderConstant stores registers index + 96 .. index + 96 + count - 1 of these 192.
constexpr int32_t kConstantRegisters = 192;
constexpr int32_t kConstantRegisterBias = 96;
constexpr uint32_t kRegisterBytes = 16;

}  // namespace jet2::calls
