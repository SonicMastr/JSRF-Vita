# The build identity of the M17 native GXM renderer (spec M17-D10).
#
# The offline shader bank is compiled from Cg that our own emitters write. A bank built by an older emitter, or with a
# different fast-vertex-lowering setting, holds programs that no longer match what the device would ask for, so the
# Vita binary carries a stamp and the bank header carries the same one; a mismatch refuses the bank
# (rhi::gxm::m17 bank header check, plan Task 14). This is the same idea as JSRF_RECOMP_FORMAT (spec M16-D13).
#
# The stamp has four parts, written as constants into a generated header:
#   kEmitterDigest        the SHA-256 over every source in JSRF_GXM_EMITTER_SOURCES (path and content hash, in list order)
#   kBankFormat           the bank file layout version; raise it with any change to the layout or key encoding
#   kFastVertexLowering   0 or 1: whether bounded vertex lowering is selected (JSRF_FAST_VERTEX_LOWERING)
#   kCgOptionsMask        every build-time option that changes emitted Cg (the kept M17-D12 levers that change sources,
#                         such as half-precision chains); 0 until a lever is kept
# The compiler (psp2cgc) is not stamped: the Vita build has no psp2cgc, and the bank builder pins it (M17-D10).
#
# Usage:  include(cmake/gxm_build_identity.cmake)
#         jsrf_gxm_build_identity(REPO <root> OUTPUT <header> FAST_VERTEX_LOWERING <0|1> [CG_OPTIONS_MASK <n>]
#                                 [DIGEST_VAR <variable>])
# Tests: tests/cmake/gxm_build_identity.

# The bank file layout version (plan Task 14 raises it when the layout changes). 2: the fixed-function vertex key gained
# its stage_fragment byte (program_keys.h).
set(JSRF_GXM_BANK_FORMAT 3)

# Every source that shapes emitted Cg, relative to the repository root. A task that adds an emitter, a dialect, a
# wrapper or an include adds its file here in the same change; a file missing from the list lets a stale bank pass.
# Headers are listed with their .cpp files because a template or declaration change shapes the output as well.
set(JSRF_GXM_EMITTER_SOURCES
  # The NV2A decoder. A bank key is a program's raw XVS words, and the Cg comes from xshader::decode, so a decoding rule
  # (a swizzle, a write mask, the r1 destination) shapes every NV2A program. xshader.h holds Instruction and Program.
  libs/xshader/include/xshader/xshader.h
  libs/xshader/src/decode.cpp
  # The enums the stage and fixed-function keys are made of (StageOp, StageArg, TexSource, CompareFunc ...): their
  # numbering decides what the key bytes mean to the emitters, so a renumbering must refuse an older bank.
  libs/rhi/include/rhi/draw_types.h
  # The NV2A vertex emitter and its lowering (shared with the GLSL dialect).
  libs/xshader/include/xshader/cg_vertex.h
  libs/xshader/include/xshader/gpu_vertex.h
  libs/xshader/include/xshader/glsl_vertex.h
  libs/xshader/include/xshader/vertex_domain.h
  libs/xshader/include/xshader/vertex_math.h
  libs/xshader/include/xshader/vertex_output.h
  libs/xshader/src/glsl_vertex.cpp
  libs/xshader/src/nv2a_ops.h
  libs/xshader/src/vertex_domain.cpp
  # The wrapper around the NV2A body: inputs, window-to-clip tail, varyings.
  libs/rhi/src/gxm/m17/nv2a_vertex_cg.h
  libs/rhi/src/gxm/m17/nv2a_vertex_cg.cpp
  # The combiner and stage emitters (the NativeCg and Cg stage dialects live beside the GLSL ones) and the rule for
  # which stage reads are direct.
  libs/rhi/src/gles2/combiner_source.h
  libs/rhi/src/gles2/combiner_source.cpp
  libs/rhi/src/gles2/stage_source.h
  libs/rhi/src/gles2/stage_source.cpp
  libs/rhi/src/gles2/direct_reads.h
  libs/rhi/src/gles2/direct_reads.cpp
  # The fixed-function and pre-transformed vertex programs, and the sampling include the combiner programs share.
  libs/rhi/src/gxm/fixed_vertices.h
  libs/rhi/src/gxm/fixed_vertices.cpp
  libs/rhi/src/gxm/shaders/fixed_function.vert.cg
  libs/rhi/src/gxm/shaders/sampling.cginc
  # The decisions that become key bits: the bias form and the mirror fold.
  libs/rhi/src/gxm/m17/sampler_words.h
  libs/rhi/src/gxm/m17/sampler_words.cpp
  # The fixed-function key the emitter writes a program for, and the M17 emitter itself (plan Task 18).
  libs/rhi/src/gxm/m17/fixed_vertex_key.h
  libs/rhi/src/gxm/m17/fixed_vertex_cg.h
  libs/rhi/src/gxm/m17/fixed_vertex_cg.cpp
  # The Cg of a combiner key: joins the read bits and the uniform layout to the combiner emitter.
  libs/rhi/src/gxm/m17/native_cg_fragment.h
  libs/rhi/src/gxm/m17/native_cg_fragment.cpp
  # The Stage-family entry point of the Cg stage dialect.
  libs/rhi/src/gxm/m17/stage_cg.h
  libs/rhi/src/gxm/m17/stage_cg.cpp
  # The uniform layout the combiner and stage Cg declare in their register_buffer blocks, field for field.
  libs/rhi/src/gxm/m17/uniform_plan.h
  libs/rhi/src/gxm/m17/uniform_plan.cpp
  # The synthetic programs of the bank: present, clear and the magenta miss fragment (plan Task 20).
  libs/rhi/src/gxm/m17/shaders/present.vert.cg
  libs/rhi/src/gxm/m17/shaders/present.frag.cg
  libs/rhi/src/gxm/m17/shaders/clear.vert.cg
  libs/rhi/src/gxm/m17/shaders/clear.frag.cg
  libs/rhi/src/gxm/m17/shaders/magenta.frag.cg)

function(jsrf_gxm_build_identity)
  cmake_parse_arguments(PARSE_ARGV 0 id "" "REPO;OUTPUT;FAST_VERTEX_LOWERING;CG_OPTIONS_MASK;DIGEST_VAR" "")
  foreach(required REPO OUTPUT FAST_VERTEX_LOWERING)
    if(NOT DEFINED id_${required})
      message(FATAL_ERROR "jsrf_gxm_build_identity requires ${required}")
    endif()
  endforeach()
  if(NOT DEFINED id_CG_OPTIONS_MASK)
    set(id_CG_OPTIONS_MASK 0)
  endif()
  if(NOT id_FAST_VERTEX_LOWERING MATCHES "^[01]$")
    message(FATAL_ERROR "FAST_VERTEX_LOWERING must be 0 or 1, not '${id_FAST_VERTEX_LOWERING}'")
  endif()

  # Hash the path with the content, so renaming or swapping two files also changes the digest. The path uses '/'.
  set(manifest "")
  foreach(source IN LISTS JSRF_GXM_EMITTER_SOURCES)
    if(NOT EXISTS "${id_REPO}/${source}")
      message(FATAL_ERROR "listed emitter source is missing: ${source} (libs/rhi/cmake/gxm_build_identity.cmake)")
    endif()
    file(SHA256 "${id_REPO}/${source}" source_digest)
    string(APPEND manifest "${source} ${source_digest}\n")
    # A change to a listed file reconfigures the build, so the stamp is recomputed. Not available in script mode.
    if(NOT CMAKE_SCRIPT_MODE_FILE)
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${id_REPO}/${source}")
    endif()
  endforeach()
  string(SHA256 digest "${manifest}")

  set(content "// Generated by libs/rhi/cmake/gxm_build_identity.cmake (spec M17-D10); never edit or commit.
#pragma once
#include <cstdint>

namespace rhi::gxm::m17::identity {
constexpr char kEmitterDigest[] = \"${digest}\";
constexpr uint32_t kBankFormat = ${JSRF_GXM_BANK_FORMAT};
constexpr uint32_t kFastVertexLowering = ${id_FAST_VERTEX_LOWERING};
constexpr uint32_t kCgOptionsMask = ${id_CG_OPTIONS_MASK};
} // namespace rhi::gxm::m17::identity
")
  # Rewrite only on change, so an unchanged stamp does not rebuild what includes it.
  set(existing "")
  if(EXISTS "${id_OUTPUT}")
    file(READ "${id_OUTPUT}" existing)
  endif()
  if(NOT existing STREQUAL content)
    get_filename_component(folder "${id_OUTPUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${folder}")
    file(WRITE "${id_OUTPUT}" "${content}")
  endif()
  if(id_DIGEST_VAR)
    set(${id_DIGEST_VAR} "${digest}" PARENT_SCOPE)
  endif()
endfunction()
