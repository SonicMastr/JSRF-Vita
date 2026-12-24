"""Patches the build's shadow copy of the decompiled source for clang and the C++ library of VitaSDK.

The decompilation (Jet2Decomp) is written for Microsoft's compiler of 2002 and is never edited or committed here;
scripts/jet2_vita_build.sh copies its src/ into the build folder and runs this over the copy. Each patch is an exact
text and how often it must occur, so a changed decompilation stops the build instead of being patched wrongly.

Usage: python patch_source.py <the shadow src folder>
"""
import re
import sys
from pathlib import Path

# (file, text to find, its replacement, how often it occurs, why)
EDITS = [
    # --- the language: what the 2002 compiler took and C++17 does not ---
    ('JSRF/Jet2.cpp', 'void main(void) {', 'int main(void) {', 1,
     'main returns int'),
    ('JSRF/Files/PlayerFileLoaders.cpp', '\t\tfor (i = 0; i < 13; i++) {', '\t\tUINT i;\n\t\tfor (i = 0; i < 13; i++) {', 1,
     "a for loop's variable no longer lives on after its loop: the two loops that reuse i get one of their own"),
    ('JSRF/Stage/CStageObjectSet.cpp', '\t\t\t\t\t\tfor (int k = 0; k < 16; k++) {',
     '\t\t\t\t\t\tint k;\n\t\t\t\t\t\tfor (k = 0; k < 16; k++) {', 1,
     'the same: the statement after this loop reads k at 16, as the original does'),
    ('JSRF/Files/FileManager.cpp',
     '\t\tDWORD tag = g_SaveData.GetSelectedTag(this->tagGangOrPlayer, (eTAGTYPE)this->tagSize, this->multiplayer);\n'
     '\t\tif (!g_SaveData.GetCustomTagSelected(',
     '\t\tDWORD tag;\n'
     '\t\ttag = g_SaveData.GetSelectedTag(this->tagGangOrPlayer, (eTAGTYPE)this->tagSize, this->multiplayer);\n'
     '\t\tif (!g_SaveData.GetCustomTagSelected(', 2,
     'a goto into this block may not pass an initialisation; it may pass a declaration (two functions have it)'),
    ('JSRF/Mission/CMission.cpp', 'if (header.offset.p > 0) {', 'if (header.offset.p != 0) {', 1,
     'a pointer is compared with zero for order: above zero is every pointer but null'),
    ('JSRF/Actor/ThrownPickup.cpp', 'void __fastcall PopMatrix() throw();\n', '', 1,
     'a second declaration with throw(), which only steered the x86 unwind tables'),
    ('MUSASHI/RiffReader.cpp', 'nodeA._Mynode() != NULL && nodeB._Mynode() != NULL',
     'nodeA != decltype(nodeA)() && nodeB != decltype(nodeB)()', 1,
     "a list iterator's node is the 2002 library's own member: an iterator made of nothing is the same test"),
    # --- wchar_t is a type of its own here; to that compiler it was unsigned short ---
    ('JSRF/Files/FileManager.cpp', 'XCreateSaveGame(drive, g_graffitiSaveName,',
     'XCreateSaveGame(drive, (LPCWSTR)g_graffitiSaveName,', 1, 'unsigned short text passed as wide text'),
    ('JSRF/Graffiti/GraffitiTagSave.cpp', 'XCreateSaveGame(root, saveGameName,',
     'XCreateSaveGame(root, (LPCWSTR)saveGameName,', 1, 'the same'),
    ('JSRF/Graffiti/GraffitiTagSave.cpp', 'WriteTagSave(0x55, g_saveGameName,',
     'WriteTagSave(0x55, (unsigned short *)g_saveGameName,', 1, 'the same, the other way'),
    # --- CRI declares three functions in cri_ext.h with other parameter types than their definitions have (the
    # arguments are the same registers either way); the defining unit does not see that declaration ---
    ('CRI/cri_ext.h', 'extern void LSC_Destroy(void *lsc);',
     '#ifndef JET2_DEFINES_LSC_Destroy\nextern void LSC_Destroy(void *lsc);\n#endif', 1, 'see above'),
    ('CRI/cri_ext.h', 'extern void ADXSJD_Destroy(ADXSJD sjd);',
     '#ifndef JET2_DEFINES_ADXSJD_Destroy\nextern void ADXSJD_Destroy(ADXSJD sjd);\n#endif', 1, 'see above'),
    ('CRI/cri_ext.h', 'extern void mwRnaSetupSnd(Sint32 a, Sint32 b);',
     '#ifndef JET2_DEFINES_mwRnaSetupSnd\nextern void mwRnaSetupSnd(Sint32 a, Sint32 b);\n#endif', 1, 'see above'),
    ('CRI/lsc.c', '#include "cri_lsc.h"', '#define JET2_DEFINES_LSC_Destroy\n#include "cri_lsc.h"', 1, 'see above'),
    ('CRI/adx_sjd.c', '#include "cri_ext.h"', '#define JET2_DEFINES_ADXSJD_Destroy\n#include "cri_ext.h"', 1, 'see above'),
    ('CRI/mw_rna.c', '#include "cri_ext.h"', '#define JET2_DEFINES_mwRnaSetupSnd\n#include "cri_ext.h"', 1, 'see above'),
]

# Single x86 instructions inside C++ functions.
EDITS += [
    ('MUSASHI/MMath.cpp', '\t\t__asm fldpi\n\t\t__asm fstp pi\n', '\t\tpi = 3.14159274f;\n', 1,
     'fldpi stored as a float: pi rounded to single precision'),
    ('MUSASHI/MMath.cpp',
     '\t\t\t__asm {\n\t\t\t\tfld a\n\t\t\t\tfsincos\n\t\t\t\tmov eax, pi\n\t\t\t\tmov ecx, dword ptr [esp+4]\n'
     '\t\t\t\tfstp c\n\t\t\t\tfstp s\n\t\t\t}\n',
     '\t\t\ts = (float)sin((double)a);\n\t\t\tc = (float)cos((double)a);\n', 1,
     'fsincos of a float, each result stored as a float (the table is snapped to 0 and 1 right after)'),
    ('MUSASHI/MGameGL.cpp', '_gcvt(val, 6, text);', 'snprintf(text, sizeof text, "%.6g", (double)val);', 1,
     "the 2002 library's _gcvt: six significant digits (the debug font; _gcvt leaves a trailing point on whole "
     'numbers, %g does not)'),
    ('MUSASHI/MGameGL.cpp', 'wvsprintfA(g_buf, fmt, (char *)((&fmt) + 1));',
     'va_list arguments;\n\tva_start(arguments, fmt);\n\tvsprintf(g_buf, fmt, arguments);\n\tva_end(arguments);', 1,
     'the arguments were taken as the stack words after fmt, which is the x86 convention; this is the same list'),
    ('MUSASHI/SmoothNormals.cpp', '__asm { stmxcsr dword ptr [g_mxcsr] }', 'g_mxcsr = 0x1FA0;', 1,
     "the SSE control word as the game finds it on the Xbox: every exception masked, round to nearest, and the "
     "precision flag an earlier inexact operation has always set"),
    ('JSRF/Files/DemoInitializer.cpp', '__asm nop', '', 1, 'a nop that only shaped the x86 code'),
]

# The XDK's Win32 layer (XAPI, C units). Its x86 instructions read the fs: segment or the time stamp counter, which
# the platform gives through the accessors of prelude.h.
EDITS += [
    ('XDK/Xapi/error.c', '__asm movzx eax, byte ptr fs:[24h]', 'return *(UCHAR *)(jet2_kpcr() + 0x24);', 1,
     "KeGetCurrentIrql: the byte at KPCR+0x24"),
    ('XDK/Xapi/thread.c', '__asm movzx eax, byte ptr fs:[24h]', 'return *(UCHAR *)(jet2_kpcr() + 0x24);', 1,
     "KeGetCurrentIrql: the byte at KPCR+0x24"),
    ('XDK/Xapi/error.c', '__asm mov eax, fs:[28h]', 'return *(void **)(jet2_kpcr() + 0x28);', 1,
     'KeGetCurrentThread: the pointer at KPCR+0x28'),
    ('XDK/Xapi/thread.c', '__asm mov eax, fs:[28h]', 'return *(void **)(jet2_kpcr() + 0x28);', 1,
     'KeGetCurrentThread: the pointer at KPCR+0x28'),
    ('XDK/Xapi/xapi0.c', '__asm mov eax, fs:[28h]', 'return *(void **)(jet2_kpcr() + 0x28);', 1,
     'KeGetCurrentThread: the pointer at KPCR+0x28'),
    ('XDK/Xapi/xapi0.c', '__asm mov eax, fs:[20h]', 'return *(void **)(jet2_kpcr() + 0x20);', 1,
     'KeGetCurrentPrcb: the pointer at KPCR+0x20'),
    ('XDK/Xapi/launch.c', '__asm mov eax, fs:[20h]', 'return *(void **)(jet2_kpcr() + 0x20);', 1,
     'KeGetCurrentPrcb: the pointer at KPCR+0x20'),
    ('XDK/Xapi/perfctr.c',
     '__declspec(naked) BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *lpPerformanceCount)\n'
     '{\n'
     '    __asm {\n'
     '        mov     ecx, DWORD PTR [esp+4]  // ecx = lpPerformanceCount\n'
     '        rdtsc\n'
     '        mov     DWORD PTR [ecx], eax\n'
     '        mov     DWORD PTR [ecx+4], edx\n'
     '        xor     eax, eax\n'
     '        inc     eax                     // return TRUE;\n'
     '        ret     4\n'
     '    }\n'
     '}\n',
     'BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *lpPerformanceCount)\n'
     '{\n'
     '    lpPerformanceCount->QuadPart = jet2_time_counter();\n'
     '    return TRUE;\n'
     '}\n', 1,
     'rdtsc into the argument, and TRUE'),
    ('XDK/Xapi/debug.c',
     '    _asm {\n'
     '        lea ecx, ast\n'
     '        mov eax, BREAKPOINT_PRINT\n'
     '        int 2dh\n'
     '        int 3\n'
     '    }\n',
     '    (void)ast;   /* no kernel debugger to print to */\n', 1,
     'int 2dh hands the string to the debug monitor: OutputDebugStringA prints nothing here'),
    # --- declarations that clang does not take ---
    ('XDK/Xapi/kthunks.c',
     'typedef char *va_list;\n'
     '#define _INTSIZEOF(n) ((sizeof(n) + sizeof(int) - 1) & ~(sizeof(int) - 1))\n'
     '#define va_start(ap, v) (ap = (va_list)&v + _INTSIZEOF(v))\n'
     '#define va_end(ap) (ap = (va_list)0)\n', '', 1,
     "the unit's own x86 va_list (arguments as stack words): the compiler's, from stdarg.h, is used instead"),
    ('XDK/Xapi/launch.c', '__declspec(dllimport) NTSTATUS NTAPI RtlNtStatusToDosError(NTSTATUS);',
     '__declspec(dllimport) ULONG NTAPI RtlNtStatusToDosError(NTSTATUS);', 1,
     "the return type xapip.h and the kernel declare (the unit returns it as a DWORD either way)"),
    ('XDK/Xapi/debug.c', 'typedef struct _UNICODE_STRING {',
     'typedef STRING *PSTRING;\ntypedef struct _UNICODE_STRING {', 1,
     'PSTRING, which the declarations below use, is declared by no header the unit includes'),
    ('XDK/Xapi/xsaveapi.c', 'HANDLE WINAPI CreateFile(PCOSTR,', 'HANDLE WINAPI CreateFileA(PCOSTR,', 1,
     'the declaration comes before the unit\'s "#define CreateFile CreateFileA", so the calls had none and the '
     'result was an implicit int'),
]

# ARM has no structured exception handling. A guarded block runs plainly, a __finally block follows it (no guarded
# block of these units returns from the function, so it is reached on every path), and an __except handler is dropped:
# a fault in the block is a crash here, not an error result.
SEH_DROPPED = 'ARM has no SEH: the handler is dropped, a fault is not caught'
SEH_PLAIN = 'ARM has no SEH: the guarded block runs plainly'
SEH_FINALLY = 'ARM has no SEH: the __finally block runs after the guarded block'
EDITS += [
    ('XDK/Xapi/heap.c', '__try {', '{', 12, SEH_PLAIN),
    ('XDK/Xapi/heap.c', '} __finally {', '} {', 6, SEH_FINALLY),
    # __leave skips the rest of the innermost guarded block: to a label after it (the filtered handlers below).
    ('XDK/Xapi/heap.c', '__leave;', 'goto LeaveGuarded;', 3, 'ARM has no SEH: __leave as a jump past its block'),
    ('XDK/Xapi/heap.c',
     '        } __except (EXCEPTION_EXECUTE_HANDLER) {\n            Status = GetExceptionCode();\n        }\n',
     '        }\n', 2, SEH_DROPPED),   # RtlZeroHeap, RtlCreateHeap
    ('XDK/Xapi/heap.c',
     '        } __except (EXCEPTION_EXECUTE_HANDLER) {\n            Result = FALSE;\n        }\n',
     '        }\n', 1, SEH_DROPPED),   # RtlFreeHeapSlowly
    ('XDK/Xapi/heap.c',
     '} __except (EXCEPTION_EXECUTE_HANDLER) {\n'
     '                                BusyBlock->Flags &= ~HEAP_ENTRY_EXTRA_PRESENT;\n'
     '                            }\n',
     '}\n', 1, SEH_DROPPED),           # RtlReAllocateHeap, reading the old block's tag
    ('XDK/Xapi/heap.c',
     '        } __except( GetExceptionCode() == STATUS_NO_MEMORY ? EXCEPTION_CONTINUE_SEARCH :\n'
     '                                                             EXCEPTION_EXECUTE_HANDLER ) {\n'
     '        }\n',
     '        }\nLeaveGuarded:;\n', 1, SEH_DROPPED),   # RtlAllocateHeapSlowly
    ('XDK/Xapi/heap.c',
     '        } __except (GetExceptionCode() == STATUS_NO_MEMORY ? EXCEPTION_CONTINUE_SEARCH :\n'
     '                                                             EXCEPTION_EXECUTE_HANDLER) {\n'
     '            BaseAddress = NULL;\n'
     '        }\n',
     '        }\nLeaveGuarded:;\n', 1, SEH_DROPPED),   # RtlReAllocateHeap

    ('XDK/Xapi/process.c', '__try {', '{', 4, SEH_PLAIN),
    ('XDK/Xapi/process.c',   # IsBadReadPtr, IsBadWritePtr
     '            __except (EXCEPTION_EXECUTE_HANDLER) {\n                return TRUE;\n            }\n', '', 2,
     SEH_DROPPED),
    ('XDK/Xapi/process.c',   # IsBadStringPtrW, IsBadStringPtrA
     '        __except (EXCEPTION_EXECUTE_HANDLER) {\n            return TRUE;\n        }\n', '', 2, SEH_DROPPED),

    ('XDK/Xapi/pathmisc.c', '__try {', '{', 2, SEH_PLAIN),
    ('XDK/Xapi/pathmisc.c', '__finally {', '{', 1, SEH_FINALLY),
    ('XDK/Xapi/pathmisc.c',
     '        __except (EXCEPTION_EXECUTE_HANDLER) {\n'
     '            XapiSetLastNTError(STATUS_ACCESS_VIOLATION);\n'
     '            return FALSE;\n'
     '            }\n', '', 1, SEH_DROPPED),

    ('XDK/Xapi/thread.c', '    __try\n    {', '    {', 1, SEH_PLAIN),
    ('XDK/Xapi/thread.c',
     '    __except (UnhandledExceptionFilter(GetExceptionInformation()))\n    {\n    }\n', '', 1,
     'ARM has no SEH: a thread\'s unhandled fault no longer reaches UnhandledExceptionFilter'),
]
# The lstr* functions of the two lcompat units return NULL (lstrlen: 0) when their copy faults.
for unit in ('XDK/Xapi/lcompat.c', 'XDK/Xapi/lcompata.c'):
    EDITS += [
        (unit, '__try {', '{', 4, SEH_PLAIN),
        (unit, '    __except (EXCEPTION_EXECUTE_HANDLER) {\n        return NULL;\n    }\n', '', 3, SEH_DROPPED),
        (unit, '    __except (EXCEPTION_EXECUTE_HANDLER) {\n        return 0;\n    }\n', '', 1, SEH_DROPPED),
    ]

# Layout checks that hold only with the 2002 C++ library: its std::vector is 16 bytes and this one's is 12, so the
# members after a vector lie 4 bytes lower. Both classes are made and read by the game's own code alone (no file is
# read into them), so the offsets are free to differ. Every other layout check of the decompilation stays on.
STALE_CHECKS = [
    ('MUSASHI/CSoundBuffer.hpp', ['check_0x4E4', 'check_0x50C', 'check_0x860', 'check_0x960']),
    ('MUSASHI/CStreamSound.hpp', ['check2_0x3D0', 'check2_0x720', 'check2_0x838']),
]

# --- XGraphics (the texture compressor and the resource headers), compiled as the decompilation has it ---
EDITS += [
    ('XDK/XGraphics/header.cpp', '    __asm bsf eax, Value\n', '    return __builtin_ctz(Value);\n', 1,
     'bsf: the lowest set bit'),
    ('XDK/XGraphics/s3_intrf.cpp', '    _asm { \n        bsf eax, [dwMask]\n        mov dwMask, eax\n    }\n',
     '    dwMask = __builtin_ctz(dwMask);\n', 1, 'bsf: the lowest set bit'),
    ('XDK/XGraphics/s3_intrf.cpp', 'unsigned short(floor(', '(unsigned short)(floor(', 1,
     'clang takes no two-word functional cast'),
]

# --- the XBE's header: XAPI reads it at its load address, where no PS Vita program has memory ---
# jet2/vita/host/xbe_header.cpp holds the header of the user's own XBE in jet2_xbe_header (the certificate's pointer
# at +0x118 re-pointed into the copy); the prelude declares it.
EDITS += [
    ('XDK/Xapi/thread.c', '#define XeImageHeader() ((XBE_HDR_STACK *)0x10000)',
     '#define XeImageHeader() ((XBE_HDR_STACK *)jet2_xbe_header)', 1, 'the header copy'),
    ('XDK/Xapi/xapiinit.c', '#define XeImageHeader() ((XBEIMAGE_HEADER *)0x10000)',
     '#define XeImageHeader() ((XBEIMAGE_HEADER *)jet2_xbe_header)', 1, 'the header copy'),
    ('XDK/Xapi/xemodule.c', '#define XeImageHeader() ((XBEIMAGE_HEADER *)0x10000)',
     '#define XeImageHeader() ((XBEIMAGE_HEADER *)jet2_xbe_header)', 1, 'the header copy'),
    ('XDK/Xapi/launch.c', '(*(XBE_CERT_HEAD **)0x10118)', '(*(XBE_CERT_HEAD **)(jet2_xbe_header + 0x118))', 1,
     'the header copy'),
    ('XDK/Xapi/pathmisc.c', '(*(XBE_CERT_HEAD **)0x10118)', '(*(XBE_CERT_HEAD **)(jet2_xbe_header + 0x118))', 1,
     'the header copy'),
    ('XDK/Xapi/xcalcsig.c', '(*(XBE_CERT_SIG **)0x10118)', '(*(XBE_CERT_SIG **)(jet2_xbe_header + 0x118))', 1,
     'the header copy'),
]

# --- kernel imports declared as pointers: on the Xbox a call of a kernel function reads the import's thunk slot ---
# Here the kernel's functions are linked by name (platform_aliases.py), so the three that heap.c declares as slots
# are functions; called as slots, the first bytes of the function's code were taken for its address.
EDITS += [
    ('XDK/Xapi/heap.c', 'extern void (NTAPI *RtlInitializeCriticalSection)(PVOID CriticalSection);',
     'extern void NTAPI RtlInitializeCriticalSection(PVOID CriticalSection);', 1, 'a function, not a thunk slot'),
    ('XDK/Xapi/heap.c', 'extern void (NTAPI *RtlEnterCriticalSection)(PVOID CriticalSection);',
     'extern void NTAPI RtlEnterCriticalSection(PVOID CriticalSection);', 1, 'a function, not a thunk slot'),
    ('XDK/Xapi/heap.c', 'extern void (NTAPI *RtlLeaveCriticalSection)(PVOID CriticalSection);',
     'extern void NTAPI RtlLeaveCriticalSection(PVOID CriticalSection);', 1, 'a function, not a thunk slot'),
]

# --- data the code needs on a 16-byte boundary, which it had in the XBE by where the linker put it ---
# CurveBase::InitKeys (0x0015F0F0) refuses a key table off a 16-byte boundary; the XBE's tables are at 0x00215A90,
# 0x00215B60 and beside them. Left to this linker two of the player's three curves were refused, and the first jump
# read a null curve (found on the device).
EDITS += [
    ('JSRF/data_00215790.cpp', 'float g_jumpCurvePoints[13][4] = {',
     '__declspec(align(16)) float g_jumpCurvePoints[13][4] = {', 1, 'a curve key table'),
    ('JSRF/data_00215790.cpp', 'float g_spareBlendCurvePoints_MAYBE[11][4] = {',
     '__declspec(align(16)) float g_spareBlendCurvePoints_MAYBE[11][4] = {', 1, 'a curve key table'),
    ('JSRF/Stage/FallingStageObjectsExec.cpp', 'float g_blendCurvePoints[11][4] = {',
     '__declspec(align(16)) float g_blendCurvePoints[11][4] = {', 1, 'a curve key table'),
]

# --- CRI's lock is a real one (jet2/vita/platform/cri_lock.cpp says why) ---
EDITS += [
    ('CRI/adx_mwin.c', """	int prio;
	if (adxm_lock_level == 0) {
		prio = GetThreadPriority((HANDLE)-2);
		SetThreadPriority((HANDLE)-2, adxm_save_tprm.prio_lock);
		adxm_cur_prio = prio;
		ResumeThread(adxm_safe_thrdhn);
	}
	adxm_lock_level++;
""", """	extern void jet2_cri_lock(void);
	jet2_cri_lock();
	adxm_lock_level++;
""", 1, "CRI's lock"),
    ('CRI/adx_mwin.c', """	if (--adxm_lock_level == 0) {
		SuspendThread(adxm_safe_thrdhn);
		SetThreadPriority((HANDLE)-2, adxm_cur_prio);
	}
""", """	extern void jet2_cri_unlock(void);
	--adxm_lock_level;
	jet2_cri_unlock();
""", 1, "CRI's lock"),
]


# The units that hold hand-written x86 (spec M28-D6), with how many functions of each are assembly from the first
# brace to the last. Such a function becomes its declaration alone; jet2/vita/engine/ defines it in C++.
ASSEMBLY_UNITS = {
    'MUSASHI/MMath.cpp': 42, 'MUSASHI/SseHelpers.cpp': 7, 'MUSASHI/CollisionPlane.cpp': 15,
    'MUSASHI/DeviceLights.cpp': 10, 'MUSASHI/LinearCurve.cpp': 7, 'MUSASHI/MeshLists.cpp': 18,
    'MUSASHI/QuadDrawing.cpp': 8, 'MUSASHI/ShadowVolumes.cpp': 5, 'MUSASHI/CDrawBuffer.cpp': 1,
    'MUSASHI/DeviceSetup.cpp': 1, 'MUSASHI/GraphicsInitialize.cpp': 1, 'MUSASHI/MGameGL.cpp': 1,
}
# A definition whose whole body is one __asm block: the header up to its closing parenthesis, then the block.
ASSEMBLY_FUNCTION = re.compile(
    r'^(?P<head>[A-Za-z_][^\n;{}#]*?\([^{};]*\))\s*\{\s*__asm\s*\{[^{}]*\}\s*\}', re.M)


def declare_assembly_functions(path, expected):
    """Replaces every all-assembly function of a unit by its declaration, with external linkage (a static one is
    defined in another file now). A member function is declared in its class already, so it only goes."""
    text = path.read_text(encoding='latin-1')

    def declaration(match):
        head = match.group('head').replace('__declspec(naked)', '').strip()
        head = re.sub(r'^static\s+', '', head)
        name = head[:head.index('(')]
        if '::' in name:
            return f'/* in C++ (jet2/vita/engine): {head} */'
        return f'{head};   /* in C++ (jet2/vita/engine) */'

    text, count = ASSEMBLY_FUNCTION.subn(declaration, text)
    if count != expected:
        raise SystemExit(f'patch_source: {path}: {count} assembly functions, expected {expected}')
    path.write_text(text, encoding='latin-1', newline='\n')


def replace(path, old, new, count, why):
    text = path.read_text(encoding='latin-1')
    found = text.count(old)
    if found != count:
        raise SystemExit(f'patch_source: {path}: {found} of the expected {count} places for: {why}')
    path.write_text(text.replace(old, new), encoding='latin-1', newline='\n')


# Logic catch-up (jet2/vita/host/catch_up_tick.cpp): asked once per tick at the main loop's RDTSC, after the update and
# before the draw; the loop's own flag then leaves the tick undrawn and unpresented. (The asm label gives the block's
# declaration C linkage.)
EDITS += [
    ('JSRF/Event/ActMan.cpp', '\t\trdtsc();\n',
     '\t\trdtsc();\n\t\t{ int jet2_catch_up_tick(int) __asm__("jet2_catch_up_tick"); if (jet2_catch_up_tick(this->m_bSkipDraw)) this->m_bSkipDraw = TRUE; }\n',
     1, 'logic catch-up'),
]

def main():
    src = Path(sys.argv[1])
    for name, old, new, count, why in EDITS:
        replace(src / name, old, new, count, why)
    # A function defined `inline` in one unit and called from others: the 2002 compiler emitted it where its own
    # unit used it, so the others found it at the link. clang emits an inline function only where it is not
    # inlined, so each one in a source file (not a header) becomes a weak ordinary definition: always emitted, and
    # the linker keeps one copy where several units define the same function. (Marking it `used` was not enough: a
    # constructor then got only its base-object symbol, and callers in other units want the complete-object one.)
    # In the C units `static __forceinline` keeps the compiler's own keyword: the prelude makes the bare inline
    # keywords weak for C, which a static function cannot be.
    for path in sorted(list(src.rglob('*.c')) + list(src.rglob('*.h'))):
        text = path.read_text(encoding='latin-1')
        plain = re.sub(r'\bstatic\s+(?:__forceinline|__inline|_inline)\b', 'static __inline__', text)
        if plain != text:
            path.write_text(plain, encoding='latin-1', newline='\n')
    for path in sorted(src.rglob('*.cpp')):
        text = path.read_text(encoding='latin-1')
        marked = re.sub(r'^inline (?=[\w:~*& ]+\()', '__attribute__((weak)) ', text, flags=re.M)
        if marked != text:
            path.write_text(marked, encoding='latin-1', newline='\n')
    # An enumeration is an int for the Xbox's compiler, whatever its values. For clang on ARM one with a value like
    # 0xFFFFFFFF (eACTID_NOTINDEXED) is unsigned, and the game's signed comparisons of action ids and flags then go
    # the other way. Every named enumeration of the C++ units gets int as its fixed type, its forward declarations
    # with it (the build allows the narrowing of such values, -Wno-c++11-narrowing).
    for path in sorted(list(src.rglob('*.cpp')) + list(src.rglob('*.hpp'))):
        text = path.read_text(encoding='latin-1')
        fixed = re.sub(r'^(\s*(?:typedef\s+)?enum\s+\w+)(\s*[{;])', r'\1 : int\2', text, flags=re.M)
        if fixed != text:
            path.write_text(fixed, encoding='latin-1', newline='\n')
    for name, expected in ASSEMBLY_UNITS.items():
        declare_assembly_functions(src / name, expected)
    for name, checks in STALE_CHECKS:
        for check in checks:
            replace(src / name, f'typedef char {check}[', f'// (not on this C++ library) typedef char {check}[', 1,
                    'a layout check after a std::vector member')


if __name__ == '__main__':
    main()
