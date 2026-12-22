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

# Layout checks that hold only with the 2002 C++ library: its std::vector is 16 bytes and this one's is 12, so the
# members after a vector lie 4 bytes lower. Both classes are made and read by the game's own code alone (no file is
# read into them), so the offsets are free to differ. Every other layout check of the decompilation stays on.
STALE_CHECKS = [
    ('MUSASHI/CSoundBuffer.hpp', ['check_0x4E4', 'check_0x50C', 'check_0x860', 'check_0x960']),
    ('MUSASHI/CStreamSound.hpp', ['check2_0x3D0', 'check2_0x720', 'check2_0x838']),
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


def main():
    src = Path(sys.argv[1])
    for name, old, new, count, why in EDITS:
        replace(src / name, old, new, count, why)
    # A function defined `inline` in one unit and called from others: the 2002 compiler emitted it where its own
    # unit used it, so the others found it at the link. clang emits an inline function only where it is not
    # inlined, so each one in a source file (not a header) is marked to be emitted always.
    for path in sorted(src.rglob('*.cpp')):
        text = path.read_text(encoding='latin-1')
        marked = re.sub(r'^inline (?=[\w:~*& ]+\()', '__attribute__((used)) inline ', text, flags=re.M)
        if marked != text:
            path.write_text(marked, encoding='latin-1', newline='\n')
    for name, expected in ASSEMBLY_UNITS.items():
        declare_assembly_functions(src / name, expected)
    for name, checks in STALE_CHECKS:
        for check in checks:
            replace(src / name, f'typedef char {check}[', f'// (not on this C++ library) typedef char {check}[', 1,
                    'a layout check after a std::vector member')


if __name__ == '__main__':
    main()
