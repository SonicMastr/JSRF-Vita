#pragma once
// Calling-convention keywords for functions the guest calls (spec M2 §3.3). On 32-bit x86 the Xbox ABI applies:
// kernel functions are __stdcall (NTAPI) unless libs/xkrnl/src/exports.cpp says otherwise. Other targets have a
// single calling convention, so the keywords expand to nothing there.
#if defined(_M_IX86)
#define XBOXAPI __stdcall
#define XFASTCALL __fastcall
#define XCDECL __cdecl
#else
#define XBOXAPI
#define XFASTCALL
#define XCDECL
#endif
