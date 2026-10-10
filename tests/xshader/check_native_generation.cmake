execute_process(COMMAND "${GENERATOR}" "${OUTPUT}" RESULT_VARIABLE generated)
if(NOT generated EQUAL 0)
  message(FATAL_ERROR "native synthetic generation failed: ${generated}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUTPUT}" "${EXPECTED}"
  RESULT_VARIABLE comparison)
if(NOT comparison EQUAL 0)
  message(FATAL_ERROR "Regenerate tests/xshader/generated_native.cpp with native_vertex_fixture_generator")
endif()
