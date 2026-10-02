// Why x86-only, and why ntdll: guest SEH frames are real Windows x86 SEH frames (the XBE's code chains them on
// fs:[0], which the host leaves alone), and EXCEPTION_RECORD has the same layout on both systems, so the Windows
// implementations are exactly right (spec M2 §4.6).
//
// Both are tail jumps, not calls. RtlUnwind captures its caller's context and resumes there when it is done, so it
// must see the guest's own return address and arguments, untouched by a wrapper frame. The Xbox and ntdll
// versions are both stdcall with the same argument lists (Ghidra: __global_unwind2 at 0x0017C2F8 and XAPI's
// RaiseException at 0x00147DF8), so the callee's RET n pops the guest's arguments.
//
// This is the one xkrnl file family that includes <windows.h> (it lives under src/x86/ and builds only for
// 32-bit Windows). Never include status.h, mm_constants.h or io_constants.h here: they clash with its macros.
#include <windows.h>

#include "xkrnl/functions.h"

namespace xkrnl {

static void* g_rtl_unwind = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlUnwind"));
static void* g_rtl_raise_exception =
    reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlRaiseException"));

__declspec(naked) void XBOXAPI RtlUnwind(PVOID, PVOID, PVOID, PVOID) {
    __asm jmp dword ptr [g_rtl_unwind]
}

__declspec(naked) void XBOXAPI RtlRaiseException(PVOID) {
    __asm jmp dword ptr [g_rtl_raise_exception]
}

}  // namespace xkrnl
