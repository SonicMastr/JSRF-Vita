#pragma once
// The Cg fragment program of a combiner key for the M17 offline bank (spec M17-D9, D10; plan Task 16). Portable code.
//
// gles2/combiner_source.cpp writes the combiner arithmetic once, for GLSL ES and for Cg. What the Cg needs beyond the
// 42 structural words comes from the program key (program_keys.h): how each sampled stage reads its texture
// (FragmentProgramKey::reads) and which numeric uniforms the program reads, in the order and at the offsets the CPU
// writes them (uniform_plan.h, fragment_layout). This file joins the two, so the bank builder, the PC collector and the
// tests all ask one function for "the Cg of this key".
#include <string>

#include "program_keys.h"

namespace rhi::gxm::m17 {

// The complete, compilable Cg program (`sce_fp_psp2`) of a Combiner-family key, or an empty string with the reason in
// `*reason` (when given) for a Stage-family key (the stage dialect is plan Task 17), an unsupported combiner state, or
// a key that carries GLSL direct-read bits or a certified alpha that is not the combiner's compare.
//
// The uniforms are exactly fragment_layout(key)'s fields, declared in a register_buffer block in that order and at
// those offsets under field_name()'s names. The emitter checks that the program reads each of them and nothing else.
std::string build_native_cg_fragment(const FragmentProgramKey& key, std::string* reason = nullptr);

}  // namespace rhi::gxm::m17
