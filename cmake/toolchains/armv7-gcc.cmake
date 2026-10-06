# The ARMv7 compile check of the portable libraries (spec M9-D8, scripts/portable_check.sh). The only ARM compiler
# installed in WSL is VitaSDK's GCC (arm-vita-eabi, GCC 15), an ARMv7-A compiler with NEON and the hard-float ABI by
# default. It is used here only as that: the check compiles the portable libraries and links nothing, so nothing
# Vita-specific is involved.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR armv7-a)

if(DEFINED ENV{VITASDK})
  set(JSRF_VITASDK "$ENV{VITASDK}")
else()
  set(JSRF_VITASDK /usr/local/vitasdk)
endif()
set(CMAKE_C_COMPILER "${JSRF_VITASDK}/bin/arm-vita-eabi-gcc")
set(CMAKE_CXX_COMPILER "${JSRF_VITASDK}/bin/arm-vita-eabi-g++")
# The compiler checks build a static library instead of linking a program.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Compile Float4's NEON backend too, which ARMv7 uses only when asked (spec M9-D5: ARMv7 NEON flushes denormals). The
# compiler enables NEON by default; the flags say so explicitly, and test_float4.cpp fails to compile without it.
set(CMAKE_C_FLAGS_INIT "-march=armv7-a -mfpu=neon -mfloat-abi=hard")
set(CMAKE_CXX_FLAGS_INIT "-march=armv7-a -mfpu=neon -mfloat-abi=hard")
add_compile_definitions(JSRF_FLOAT4_ARMV7_NEON)
# There is nothing to run the tests on (spec M9 R4): they are compiled, not linked.
set(JSRF_PORTABLE_COMPILE_ONLY ON CACHE BOOL "" FORCE)
# The toolchain's newlib has no sigaltstack flags (SA_ONSTACK), which doctest's crash handler uses.
add_compile_definitions(DOCTEST_CONFIG_NO_POSIX_SIGNALS)
