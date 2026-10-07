# The PS Vita build (spec M13 §3, M15; scripts/vita_build.sh). VitaSDK's own toolchain file sets up arm-vita-eabi GCC,
# the Vita tools (vita-elf-create, vita-make-fself, vita-mksfoex, vita-pack-vpk) and the variable VITA; JSRF_VITA then
# makes the root CMakeLists.txt build cmake/vita_build.cmake's targets instead of the Windows host.
if(DEFINED ENV{VITASDK})
  set(JSRF_VITASDK "$ENV{VITASDK}")
else()
  set(JSRF_VITASDK /usr/local/vitasdk)
endif()
include("${JSRF_VITASDK}/share/vita.toolchain.cmake")
set(JSRF_VITA ON CACHE BOOL "Build for the PS Vita (cmake/vita_build.cmake)" FORCE)
