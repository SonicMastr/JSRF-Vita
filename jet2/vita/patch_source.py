"""Patches the build's shadow copy of the decompiled source for clang and the C++ library of VitaSDK.

The decompilation (Jet2Decomp) is written for Microsoft's compiler of 2002 and is never edited or committed here;
scripts/jet2_vita_build.sh copies its src/ into the build folder and runs this over the copy. Each patch is an exact
text and how often it must occur, so a changed decompilation stops the build instead of being patched wrongly.

Usage: python patch_source.py <the shadow src folder>
"""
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

# Layout checks that hold only with the 2002 C++ library: its std::vector is 16 bytes and this one's is 12, so the
# members after a vector lie 4 bytes lower. Both classes are made and read by the game's own code alone (no file is
# read into them), so the offsets are free to differ. Every other layout check of the decompilation stays on.
STALE_CHECKS = [
    ('MUSASHI/CSoundBuffer.hpp', ['check_0x4E4', 'check_0x50C', 'check_0x860', 'check_0x960']),
    ('MUSASHI/CStreamSound.hpp', ['check2_0x3D0', 'check2_0x720', 'check2_0x838']),
]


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
    for name, checks in STALE_CHECKS:
        for check in checks:
            replace(src / name, f'typedef char {check}[', f'// (not on this C++ library) typedef char {check}[', 1,
                    'a layout check after a std::vector member')


if __name__ == '__main__':
    main()
