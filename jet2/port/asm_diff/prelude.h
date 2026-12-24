// The first thing every unit of the decompiled game sees on the PS Vita (scripts/jet2_vita_build.sh includes it).
//
// The game and the XDK's headers were written for Microsoft's x86 compiler of 2002. This header says what that
// compiler said about itself, so the XDK's headers take their x86 Xbox branch, and gives the Microsoft-only words
// clang has no ARM meaning for.

// The wide-string functions with the Xbox's 16-bit wchar_t (jet2/vita/platform/ms_wide_strings.c). They take names
// of their own: the C library's have a 32-bit wchar_t, and SDL calls those. Defined before any header is read, so
// that the C library's declarations take the new names too; for C only: the C++ library's <cwchar> undefines such
// macros, and no C++ unit of the game calls these (the XAPI's C units do).
#ifndef __cplusplus
#define wcslen jet2_wcslen
#define wcscpy jet2_wcscpy
#define wcsncpy jet2_wcsncpy
#define wcscat jet2_wcscat
#define wcscmp jet2_wcscmp
#define wcsstr jet2_wcsstr
#define _wcsicmp jet2_wcsicmp
#define _snwprintf jet2_snwprintf
#define vswprintf jet2_vswprintf
#endif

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

// The processor registers the XDK's libraries read with x86 instructions, which the platform defines. The patches of
// jet2/vita/patch_source.py call these in place of the assembly.
//   jet2_kpcr: the current thread's KPCR, what fs:[n] addresses for n != 0 (fs:[20h] the processor block, fs:[24h]
//     the IRQL, fs:[28h] the current thread).
//   jet2_tib: the current thread's TIB, what fs:[0] addresses (the exception list and the stack limits). On the Xbox
//     the TIB is the start of the KPCR; both exist because our kernel keeps them apart.
//   jet2_time_counter: what rdtsc read; QueryPerformanceFrequency says it counts at 733,333,333 Hz.
#ifdef __cplusplus
extern "C" {
#endif
unsigned char *jet2_kpcr(void);
unsigned char *jet2_tib(void);
unsigned long long jet2_time_counter(void);
// The header of the user's XBE, which XAPI reads (the stack size, the certificate, the TLS directory): a copy the
// host fills at start (jet2/vita/host/xbe_header.cpp), in place of the Xbox's load address 0x10000.
extern unsigned char jet2_xbe_header[];
#ifdef __cplusplus
}
#endif

// The C++ library's headers before the XDK's: windef.h defines min and max as macros, which the library's own
// headers cannot be read under.
// In C (gnu89) an `inline` function without `static` is an ordinary external definition, so the inline functions
// of the XDK's headers (D3DX's vectors, winnt.h's shifts) and of the XAPI units were defined once in every C unit
// and collided at the link. They are made weak, so the linker keeps one copy of each. (`static` would not do:
// some are declared without it first, and the first declaration decides the linkage.)
#ifndef __cplusplus
#define __forceinline __inline__ __attribute__((weak))
#define __inline __inline__ __attribute__((weak))
#define _inline __inline__ __attribute__((weak))
#endif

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
