# The ARMv7 Linux build of the portable libraries and their tests (spec M9-D8, scripts/portable_check.sh), for the
# Vita's CPU: a Cortex-A9 with VFPv3 and NEON, hard-float ABI. Ubuntu's cross compiler (package
# g++-arm-linux-gnueabihf) builds it and the tests run under qemu-arm -cpu cortex-a9 (package qemu-user). Neither is
# installed by the project: installing them is the user's choice (spec M9 R4).
#
# Float4 runs its scalar backend on VFP here, as the Vita does (spec M9-D5). JSRF_FLOAT4_ARMV7_NEON in the C++ flags
# selects the NEON backend instead, whose arithmetic flushes denormals whatever FPSCR says, so the tests that compare it
# with the scalar reference over denormals fail there by design.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR armv7-a)
set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)
# -Wno-psabi, as cmake/vita_build.cmake has it: GCC notes, at every std::vector of a 64-bit type, that its passing
# changed in GCC 7.1, which matters to no one here and would fill the build's output.
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -Wno-psabi")
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -Wno-psabi")
set(CMAKE_FIND_ROOT_PATH /usr/arm-linux-gnueabihf)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# ctest runs the test program through the emulator, on the Vita's core.
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf)
