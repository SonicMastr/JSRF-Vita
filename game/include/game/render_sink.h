#pragma once
// Spec M22-R8: a host's direct entry to D3DDevice_SetVertexShaderConstant (0x001905F0, stdcall: register, data, count).
// jsrf-native installs it when the XDK replacement owns that address, so that the render library's constant dispatcher
// (game/src/render/vertex_constants.cpp) calls the replacement's C++ function and not the guest-call registry (a lookup
// and a word invoker a call: 0.28 ms a frame in R7's measurement). Null (the hybrid host, the tests) keeps the registry
// call.
#include <xmem/guest.h>

#include <cstdint>

namespace game::render {

using VertexConstantSink = void (*)(int32_t first_register, xmem::GuestAddr data, uint32_t count);
inline VertexConstantSink g_vertex_constant_sink = nullptr;

}  // namespace game::render
