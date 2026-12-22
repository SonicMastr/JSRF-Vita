// <windows.h> for the PS Vita: as much of Windows' interface as Jet2's host units and the port use. The functions are
// in platform/src, on sceKernel* and sceIo*; tests/platform runs them on a PC.
//
// It stands before Jet2's own <windows.h> for systems without Windows (host/posix), which describes 64-bit ones. The
// names, numbers and layouts are Microsoft's documentation's.
#pragma once

#include <win32/types.h>
#include <win32/constants.h>
#include <win32/structures.h>
#include <win32/functions.h>
#include <win32/interlocked.h>
#include <win32/c_library.h>
#include <winuser.h>
