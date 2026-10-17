#pragma once
// M17 native GXM renderer: the Cg program of a Stage-family key (spec M17-D9 "Stages", D10; plan Task 17). Portable code.
//
// The stage dialect itself is gles2::build_stage_source(..., StageDialect::NativeCg): the fixed-function texture-stage
// arithmetic and the alpha test, line for line the GLSL's. This entry point is the only caller the renderer and the
// bank builder need. It reads what the program is specialized by from the key, nothing else:
//
//   key.stage              the two stages' operations and arguments, and the alpha compare (values[12])
//   key.certified_alpha    must equal values[12]; Always (the opaque-alpha certificate, M17-D20) emits no alpha test
//   key.reads[n]           per sampled stage: whether the LOD bias is a shader uniform (BiasForm::ShaderBias, else the
//                          read is a direct tex2D) and the mirror folds of a colour target. unit_q has no effect:
//                          fixed-function stage coordinates are read as .xy with no divide, as in the GLSL.
//   fragment_layout(key)   the register_buffer block: the program declares exactly these fields, at these offsets, so
//                          the CPU writer (uniform_plan.h) and the shader cannot disagree.
#include <string>

#include "program_keys.h"

namespace rhi::gxm::m17 {

// The complete Cg source for psp2cgc `-profile sce_fp_psp2`, or false with a reason and an empty source (a key that
// is not a Stage-family key, a malformed stage value, or a certified_alpha that differs from the stage key's compare).
bool build_native_cg_stage(const FragmentProgramKey& key, std::string& source, std::string& reason);

// The source alone; empty when the key is rejected.
std::string build_native_cg_stage(const FragmentProgramKey& key);

}  // namespace rhi::gxm::m17
