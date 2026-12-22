// The first header of every unit of the game (build/flags.py puts it before Jet2's x64/include/ptr32.h). The game and
// the XDK were written for one compiler, Microsoft's for the Xbox; this lets clang and newlib stand in for it.
//
// Jet2 has a header of this name for its 64-bit systems, where a long and a pointer have to be made the Xbox's size
// first. On the Vita both are four bytes as they are. So a long stays a long, the library's printf reads %ld as the
// game means it, and the XDK's headers may take their x86 branches. wchar_t is made 16 bits by -fshort-wchar.
#pragma once

// -------- the library, before anything below changes a name or the packing: -fpack-struct=4 is for the game's
// structures, and newlib and libstdc++ were built without it
#pragma pack(push, 8)

// clang wants stdlib.h's calloc and free, which promise not to throw, before malloc.h's, which do not say
#include <stdlib.h>
#include <malloc.h>

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#ifdef __cplusplus
// containers and texts
#include <list>
#include <string>
#include <unordered_map>
#include <vector>
// the rest that the game and the engine's functions use
#include <algorithm>
#include <cmath>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <typeinfo>
#include <utility>
#endif

// the processor's own: NEON, and Microsoft's names for the atomics and the clock
#include <arm_neon.h>
#include <intrin.h>

#pragma pack(pop)

#ifdef __cplusplus
extern "C" char * _gcvt(double, int digits, char * to);   // platform/src/win32_misc.cpp
#else
char * _gcvt(double, int digits, char * to);
#endif

// -------- names that the game or the XDK's winsock.h gives to something else than the library does: a unit has seen
// the library's by now, and from here on writes these
#define main game_main   // host/platform_main.cpp has the program's
#define fmax game_fmax   // MMath.cpp's, which treat an unordered pair as the original's code does
#define fmin game_fmin
#define rint game_rint   // gives an int
#define fd_set xdk_fd_set
#define select xdk_select
#define timeval xdk_timeval
#define u_char xdk_u_char
#define u_int xdk_u_int
#define u_long xdk_u_long
#define u_short xdk_u_short

// -------- what the XDK's headers look for: Visual C++ 7.0 for x86 Windows
#ifndef _MSC_VER
#define _MSC_VER 1300
#endif
#define _INTEGRAL_MAX_BITS 64
#define _M_IX86 600
#define _WIN32 1
#define _X86_ 1
