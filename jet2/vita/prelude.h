// The first thing every unit of the decompiled game sees on the PS Vita (scripts/jet2_vita_build.sh includes it).
//
// The game and the XDK's headers were written for Microsoft's x86 compiler of 2002. This header says what that
// compiler said about itself, so the XDK's headers take their x86 Xbox branch, and gives the Microsoft-only words
// clang has no ARM meaning for.
#pragma once

// VitaSDK's C library first, as it is: the XDK's headers and the game include these names again and get nothing new.
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// What the XDK's headers test (winnt.h, windef.h, xtl.h): an x86 Windows target, the Xbox variant, and the compiler
// version of Visual C++ 7.0 (13.00).
#define _WIN32 1
#define _X86_ 1
#define _M_IX86 600
#define _XBOX 1
#define _MSC_VER 1300
#define _INTEGRAL_MAX_BITS 64

// Calling conventions are x86's: on ARM every function has the one AAPCS convention. (The 32-bit x86 build of the
// assembly tests, jet2/tests/asm_diff, keeps them: there the original assembly runs with its own conventions.)
#ifndef __i386__
#define __cdecl
#define __stdcall
#define __fastcall
#define __thiscall
#define _cdecl
#define _stdcall
#define _fastcall
#endif

// The C++ library's headers before the XDK's: windef.h defines min and max as macros, which the library's own
// headers cannot be read under.
#ifdef __cplusplus
#include <algorithm>
#include <cmath>
#include <list>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>
#endif

// The game has functions of its own named rint, fmin and fmax, with other types than C99's (the 2002 C library had
// none of the three). Every unit sees the game's under another name, so both can be declared.
#define rint jet2_rint
#define fmin jet2_fmin
#define fmax jet2_fmax
