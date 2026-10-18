#pragma once
// The vertex half of a fixed-function draw (spec M3b §4.4; ruling R6) is the back's (xd3d8_back/fixed_function.h). This
// is its front-side form over the live device: the live shadows and the device's BackState, warnings to the kernel log
// (draw_state.cpp), for xd3d8's tests and the synchronous draws of plan Task T2.2.
#include <xd3d8_back/fixed_function.h>

#include "device.h"

namespace xd3d8::detail {

void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms);

}  // namespace xd3d8::detail
