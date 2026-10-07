# The render interface (umbrella spec §9.1; spec M3a §4.2, M3b §4.2): portable C++17 over xplat.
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
target_include_directories(rhi PUBLIC include PRIVATE src)
target_compile_features(rhi PUBLIC cxx_std_17)
target_link_libraries(rhi PUBLIC xplat)
target_link_libraries(rhi PRIVATE SDL3::SDL3-static)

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
set(rhi_generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${rhi_generated_dir})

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
target_include_directories(rhi PRIVATE ${rhi_generated_dir})
