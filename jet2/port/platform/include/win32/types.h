// Windows' names for numbers, texts and handles, and its marks on functions.
//
// A DWORD has to be an unsigned int and a LONG an int. uint32_t and int32_t will not do: to newlib they are longs, and
// the game's units, which this layer is linked with, see ints there; C++ puts the type into a function's linked name.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

typedef int BOOL;
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef unsigned int DWORD;
typedef long long LONGLONG;
typedef unsigned long long ULONGLONG;

typedef short SHORT;
typedef int INT;
typedef int LONG;
typedef int HRESULT;
typedef DWORD UINT;
typedef DWORD UINT32;
typedef DWORD ULONG;
typedef LONGLONG LONG64;
typedef ULONGLONG DWORD64;
typedef ULONGLONG ULONG64;

// as wide as a pointer
typedef size_t SIZE_T;
typedef uintptr_t DWORD_PTR;
typedef uintptr_t UINT_PTR;
typedef uintptr_t ULONG_PTR;

typedef void* LPVOID;
typedef DWORD* LPDWORD;
typedef const char* LPCSTR;
// The compiler's wchar_t: whoever includes this is built with the same -fshort-wchar as the platform layer, or both
// without it. (The game's units have 16-bit ones and do not include this.)
typedef const wchar_t* LPCWSTR;

typedef void* HANDLE;
typedef HANDLE HMODULE;
typedef HANDLE HWND;

// ARM has one calling convention. clang takes Microsoft's words for them, GCC does not; newlib's <sys/cdefs.h> has
// some of them already.
#define WINAPI
#define CALLBACK
#ifndef __clang__
#ifndef __cdecl
#define __cdecl
#endif
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __fastcall
#define __fastcall
#endif
#ifndef __forceinline
#define __forceinline __attribute__((always_inline)) inline
#endif
#ifndef __int64
#define __int64 long long
#endif
#endif
