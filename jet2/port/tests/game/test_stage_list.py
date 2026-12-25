"""Writes StageBin::ListSorted, the stage's draws and the mesh tests as the game has them, without and with the edits
of jet2/port/game/stage_list_patches.py, and builds and runs test_stage_list.cpp on them beside the list job of
game/stage_list.h: once with AddressSanitizer and UBSan, once with ThreadSanitizer. The texts are Jet2's, so they are
written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import platform
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='stage_list')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
LIST = runpy.run_path(str(PORT / 'game' / 'stage_list_patches.py'))
EDITS = LIST['GAME_EDITS']
LATER = runpy.run_path(str(TESTS.parents[1] / 'game' / 'place_patches.py'))['GAME_EDITS']

SORTED = 'JSRF/Mission/TalkTriggers.cpp'
STAGE = 'JSRF/Files/StageBin.cpp'
MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'
PROGRESS = 'JSRF/Mission/Progress.cpp'
# (file, the functions' signatures, the include file's name)
WANTED = [
    (SORTED, ['float StageBin::ListSorted() {'], 'list'),
    (STAGE, ['void StageBin::RadixPass(UINT shift) {'], 'radix'),
    (STAGE, ['void StageBin::DrawSorted() {', 'void StageBin::DrawStatic() {', 'void StageBin::DrawTransparent() {'],
     'draw'),
    (MESH_DRAW, ['BOOL IsMeshVisible(DWORD flags, ProgressMesh * mesh) {',
                 'void DrawMesh4(Progress * progress, ProgressMesh * mesh) {'], 'mesh'),
    (PROGRESS, ['void Progress::Draw(Motion * anim, float frame) {', 'void Progress::DrawMeshes(ProgressMesh * mesh, int function) {',
                'void Progress::DrawMode2(Motion * anim, float frame) {',
                'void Progress::DrawMode6(Motion * anim, float frame) {',
                'void Progress::DrawFlat(ProgressMesh * meshes, ProgressMesh * secondMesh_MAYBE) {'], 'progress'),
]


def without_edits(rel, text, edits=None):
    for name, old, new, count, why in reversed(EDITS if edits is None else edits):
        if name == rel:
            found = text.count(new)
            assert found == count, f'{rel}: {found} of the {count} places of an edit'
            text = text.replace(new, old)
    return text


def cache():
    folder = Path.home() / '.cache'
    folder.mkdir(exist_ok=True)
    return folder


def main():
    for name, old, new, count, why in EDITS:
        shadow_text(name)   # every anchor is in its file, as often as said
    with tempfile.TemporaryDirectory(prefix='jet2-stage-list-', dir=cache()) as folder:   # deleted at the end
        out = Path(folder)
        for rel, signatures, stem in WANTED:
            # place_patches.py's edits come after and change what these brought in: test_place.py covers them
            patched = without_edits(rel, shadow_text(rel), LATER)
            plain = without_edits(rel, patched)
            for label, text in (('original', plain), ('patched', patched)):
                functions = '\n\n'.join(function_text(text, signature) for signature in signatures)
                (out / f'{label}_{stem}.inc').write_bytes(functions.encode('latin-1'))
        sources = [str(TESTS / 'test_stage_list.cpp'), '-I', str(out), '-I', str(PORT / 'game'), '-I', str(PORT / 'gxm')]
        flags = ['g++', '-std=c++17', '-O2', '-g', '-ffp-contract=off', '-fpermissive', '-w', '-pthread']
        for name, extra, wrap in (('sanitized', ['-fsanitize=address,undefined', '-fno-sanitize-recover=all'], []),
                                  # ThreadSanitizer refuses some of the address layouts ASLR picks (WSL2): without it
                                  ('tsan', ['-fsanitize=thread'], ['setarch', platform.machine(), '-R'])):
            program = str(out / f'stage_list_{name}')
            subprocess.run(flags + extra + sources + ['-o', program], check=True)
            result = subprocess.run(wrap + [program], env={'TSAN_OPTIONS': 'halt_on_error=1'})
            if result.returncode:
                return result.returncode
    return 0


if __name__ == '__main__':
    sys.exit(main())
