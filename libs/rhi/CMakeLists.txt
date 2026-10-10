# The render interface (umbrella spec §9.1; spec M3a §4.2, M3b §4.2): portable C++17 over xplat, with two GPU backends:
# SDL GPU on Windows (src/sdlgpu/, Direct3D 12 with DXBC programs) and OpenGL ES 2.0 everywhere (src/gles2/; spec M13
# §3, M15), on a desktop through SDL3 and on the PS Vita through vitaGL.
add_library(rhi STATIC
  src/frame_list.cpp
  src/validate.cpp
  src/frame_queue.cpp
  src/null_backend.cpp
  src/draw_types.cpp
  src/texture_table.cpp
  src/probe.cpp
  src/probe_report.cpp
  src/arena_runs.cpp
  src/pass_clear.cpp
  src/program_uniforms.cpp
  src/gles2/gl_api.cpp
  src/gles2/gl_driver.cpp
  src/gles2/gl_formats.cpp
  src/gles2/program_inputs.cpp
  src/gles2/combiner_source.cpp
  src/gles2/programs.cpp
  src/gles2/program_cache.cpp
  src/gles2/texture_store.cpp
  src/gles2/gles2_backend.cpp)
target_include_directories(rhi PUBLIC include PRIVATE src)
target_compile_features(rhi PUBLIC cxx_std_17)
target_link_libraries(rhi PUBLIC xplat)
target_link_libraries(rhi PRIVATE SDL3::SDL3-static)

# Where the GLES2 backend's context comes from (src/gles2/gl_context.h).
if(VITA)
  if(JSRF_VITA_RAZOR)
    target_sources(rhi PRIVATE src/gles2/razor_vita.cpp)
    target_compile_definitions(rhi PRIVATE JSRF_RAZOR_GPU_FRAME=${JSRF_RAZOR_GPU_FRAME})
    target_link_libraries(rhi PRIVATE SceRazorCapture_stub)
    target_link_options(rhi INTERFACE
      "-Wl,--wrap=sceGxmInitialize" "-Wl,--wrap=sceGxmVshInitialize" "-Wl,--wrap=sceGxmTerminate"
      "-Wl,--wrap=sceGxmBeginScene" "-Wl,--wrap=sceGxmDisplayQueueAddEntry"
      "-Wl,--undefined=__wrap_sceGxmInitialize")
  endif()
  # vitaGL and what it needs from VitaSDK: vitaShaRK and the SceShaccCg runtime compiler it drives, NEON math, and the
  # system modules it calls.
  target_sources(rhi PRIVATE src/gles2/context_vita.cpp src/gles2/program_cache_vita.cpp
    src/gles2/vita_compressed_tail.cpp src/gles2/vita_compressed_upload.cpp
    src/gles2/vita_compressed_upload_status.cpp)
  find_library(rhi_vitagl_archive vitaGL REQUIRED)
  file(SHA256 "${rhi_vitagl_archive}" rhi_vitagl_sha256)
  set(rhi_vitagl_cache_verified 0)
  if(rhi_vitagl_sha256 STREQUAL "11e733b57b5cb486ea77d7d9e180ec6ab0fcf976f3e549059e0f5404d227c2a1")
    set(rhi_vitagl_cache_verified 1)
    # vgl.o's temporary pool ignores alignment; gpu_utils.o's transfer calls
    # require 16-byte payloads. Wrap only this archive's verified pool ABI.
    target_link_options(rhi INTERFACE "-Wl,--wrap=vgl_reserve_data_pool" "-Wl,--wrap=sceGxmTransferCopy"
      "-Wl,--wrap=glCompressedTexImage2D"
      # The wrapped references arise in vitaGL, after rhi's static archive.
      # Pull the compatibility object before scanning that later library.
      "-Wl,--undefined=__wrap_sceGxmTransferCopy" "-Wl,--undefined=__wrap_glCompressedTexImage2D")
  else()
    message(STATUS "vitaGL archive has unverified program serialization; shader cache disabled")
  endif()
  target_compile_definitions(rhi PRIVATE JSRF_VITAGL_SHA256="${rhi_vitagl_sha256}"
    JSRF_VITAGL_CACHE_VERIFIED=${rhi_vitagl_cache_verified}
    JSRF_VITAGL_POOL_VERIFIED=${rhi_vitagl_cache_verified})
  target_link_libraries(rhi PRIVATE vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub
    SceKernelDmacMgr_stub SceGxm_stub SceDisplay_stub SceAppMgr_stub SceCommonDialog_stub SceIme_stub
    SceSysmodule_stub)
else()
  target_sources(rhi PRIVATE src/gles2/context_sdl.cpp)
endif()

# The GLES2 programs (spec M13 §3): GLSL ES 1.00 sources embedded as strings in a generated header, compiled by the
# driver when the backend starts (vitaGL translates them to Cg for vitaShaRK on the Vita).
set(rhi_glsl_dir ${CMAKE_CURRENT_SOURCE_DIR}/src/gles2/shaders)
set(rhi_generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${rhi_generated_dir})
set(rhi_glsl_sources
  ${rhi_glsl_dir}/common.glsl ${rhi_glsl_dir}/alpha_test.glsl ${rhi_glsl_dir}/fixed.vert.glsl
  ${rhi_glsl_dir}/stages.frag.glsl ${rhi_glsl_dir}/combiners.frag.glsl ${rhi_glsl_dir}/present.vert.glsl
  ${rhi_glsl_dir}/present.frag.glsl)
add_custom_command(
  OUTPUT ${rhi_generated_dir}/gles2_shaders.h
  COMMAND ${CMAKE_COMMAND} -DSHADER_DIR=${rhi_glsl_dir} -DOUT=${rhi_generated_dir}/gles2_shaders.h
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_glsl.cmake
  DEPENDS ${rhi_glsl_sources} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_glsl.cmake
  COMMENT "Embedding the GLES2 programs"
  VERBATIM)
target_sources(rhi PRIVATE ${rhi_generated_dir}/gles2_shaders.h)
target_include_directories(rhi PRIVATE ${rhi_generated_dir})

if(NOT WIN32)
  return()
endif()

# The SDL GPU backend (spec M3a-D3, M3b §4.2), Windows only: its device takes DXBC, which pins Direct3D 12.
target_sources(rhi PRIVATE
  src/sdlgpu/sdlgpu_backend.cpp
  src/sdlgpu/fixed_programs.cpp
  src/sdlgpu/gpu_formats.cpp
  src/sdlgpu/pipeline_cache.cpp
  src/sdlgpu/sampler_cache.cpp
  src/sdlgpu/texture_store.cpp
  src/sdlgpu/frame_upload.cpp
  src/sdlgpu/render_target.cpp
  src/sdlgpu/fixed_resources.cpp
  src/sdlgpu/frame_probe.cpp)

# The fixed GPU programs (spec M3b §4.4, M3b-D3): HLSL compiled at build time by the Windows SDK's fxc to DXBC shader
# model 5.1, then embedded as byte arrays in a generated header, so no compiled shader is committed. The developer
# shell (scripts/build.ps1, or an IDE's Visual Studio environment) puts the SDK's bin folder on PATH and sets
# WindowsSdkVerBinPath (risk M3b-R6).
find_program(JSRF_FXC fxc
  HINTS "$ENV{WindowsSdkVerBinPath}x64" "$ENV{WindowsSdkVerBinPath}x86"
  DOC "fxc.exe, the HLSL compiler of the Windows SDK")
if(NOT JSRF_FXC)
  message(FATAL_ERROR "fxc.exe (the HLSL compiler) was not found. It ships with the Windows SDK: install the "
    "Windows SDK component of Visual Studio or of the Build Tools, then build from their developer shell "
    "(scripts/build.ps1 enters it).")
endif()

set(rhi_shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/src/sdlgpu/shaders)

# One fxc run. /T: the profile. /E main: the entry point. /WX: a shader warning fails the build like a C++ one
# (AGENTS.md: output stays warning-free). /Fo: the compiled DXBC.
function(rhi_compile_hlsl profile source output)
  add_custom_command(
    OUTPUT ${output}
    COMMAND ${JSRF_FXC} /nologo /WX /T ${profile} /E main /I ${rhi_shader_dir} /Fo ${output} ${source}
    DEPENDS ${source} ${rhi_shader_dir}/fixed_common.hlsli
    COMMENT "fxc ${profile} ${source}"
    VERBATIM)
endfunction()
rhi_compile_hlsl(vs_5_1 ${rhi_shader_dir}/fixed.vs.hlsl ${rhi_generated_dir}/fixed.vs.dxbc)
rhi_compile_hlsl(ps_5_1 ${rhi_shader_dir}/fixed.ps.hlsl ${rhi_generated_dir}/fixed.ps.dxbc)
add_custom_command(
  OUTPUT ${rhi_generated_dir}/fixed_shaders.h
  COMMAND ${CMAKE_COMMAND} -DVS=${rhi_generated_dir}/fixed.vs.dxbc -DPS=${rhi_generated_dir}/fixed.ps.dxbc
          -DOUT=${rhi_generated_dir}/fixed_shaders.h -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
  DEPENDS ${rhi_generated_dir}/fixed.vs.dxbc ${rhi_generated_dir}/fixed.ps.dxbc
          ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
  COMMENT "Embedding the fixed GPU programs"
  VERBATIM)
# Listing the header as a source makes the target depend on it, so it is generated before fixed_programs.cpp compiles.
target_sources(rhi PRIVATE ${rhi_generated_dir}/fixed_shaders.h)
