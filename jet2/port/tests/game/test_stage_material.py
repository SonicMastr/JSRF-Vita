"""DrawMesh3 asks a part's material for the one word it reads, the specular colour (game/stage_patches.py): that it reads
no other, and that the game's GetMaterialPart makes the same word when asked for it alone as when asked for all five.
The game's two colour packers make the words they made without their NEON start (game/maths_patches.py, colour_pack.h).
The second half runs the game's text, written into a temporary folder under $HOME/.cache, never inside the repository."""
import re
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='stage_material')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
STAGE = runpy.run_path(str(TESTS.parents[1] / 'game' / 'stage_patches.py'))
MATHS = runpy.run_path(str(TESTS.parents[1] / 'game' / 'maths_patches.py'))
STAGE_LIST = runpy.run_path(str(TESTS.parents[1] / 'game' / 'stage_list_patches.py'))   # applied after STAGE's

MESH = 'JSRF/Mission/ProgressMeshDraw.cpp'
LIST = 'JSRF/Mission/TalkTriggers.cpp'


def check_list_sorted_only_asks():
    """The walk of the sorted objects only asks ahead: without the lines the edit adds, the text is the game's (the list
    job's lines, tests/game/test_stage_list.py, are taken out first)."""
    signature = 'float StageBin::ListSorted()'
    text = shadow_text(LIST)
    plain = text
    for name, old, new, count, why in STAGE_LIST['GAME_EDITS'][::-1] + STAGE['GAME_EDITS']:
        if name == LIST:
            assert plain.count(new) == count, why
            plain = plain.replace(new, old)
    patched, plain = function_text(text, signature), function_text(plain, signature)
    assert '__builtin_prefetch' in patched, 'no asks'
    assert 'jet2' not in plain and '__builtin' not in plain, plain
    added = [line for line in patched.splitlines() if line not in plain.splitlines()]
    assert not any(re.search(r'(?<![=!<>])=(?!=)', line) for line in added), added


def check_draw_mesh_3_reads_one_word():
    function = function_text(shadow_text(MESH), 'void DrawMesh3(Progress * progress, ProgressMesh * mesh)')
    declared = function.index('DWORD material[5];')
    asked = function[declared:function.index('UINT bits', declared)]
    assert 'GetMaterialPart(part->texture, 2, &material[1])' in asked, asked
    assert asked.count('GetMaterialPart') == 1, 'one ask'
    after = function[function.index('UINT bits', declared):]
    uses = re.findall(r'\bmaterial\b(\[\w+\])?', after)
    assert uses and set(uses) == {'[1]'}, f'DrawMesh3 reads more of the material than the specular colour: {uses}'


HARNESS = r'''
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include "colour_pack.h"
#define __stdcall
typedef uint32_t DWORD, UINT, HRESULT;
struct D3DVECTOR { float x, y, z; };
struct D3DVECTOR4 { float x, y, z, w; };
struct D3DMATERIAL8 { D3DVECTOR4 Diffuse, Ambient, Specular, Emissive; float Power; };
struct MaterialSlot { D3DMATERIAL8 material; };
static inline int rint_(float x) {   // CVTSS2SI: 80000000h past an int and for a NaN
    return x >= -2147483648.0f && x < 2147483648.0f ? static_cast<int>(lrintf(x)) : INT32_MIN;
}
#define rint rint_
struct CColourPacker { DWORD PackColour(D3DVECTOR4 * v); DWORD scalePack(D3DVECTOR * v); };
struct PlainPacker { DWORD PackColour(D3DVECTOR4 * v); DWORD scalePack(D3DVECTOR * v); };   // the game's, unedited
static MaterialSlot slots[4];
static MaterialSlot * Slot(UINT index) { return &slots[index]; }
struct CMGameGL { CColourPacker sub; HRESULT GetMaterialPart(int index, UINT what, DWORD * out); };
#include "game.inc"
int main() {
    std::mt19937 random(7);
    std::uniform_real_distribution<float> colour(-0.5f, 1.5f);
    CMGameGL gl;
    PlainPacker plain;
    for (int run = 0; run < 200000; run++) {
        float * f = &slots[run % 4].material.Diffuse.x;
        for (int i = 0; i < 17; i++) f[i] = colour(random);
        if (run % 7 == 0) slots[run % 4].material.Specular.x = std::nanf("");
        if (run % 11 == 0) slots[run % 4].material.Diffuse.y = colour(random) * 1e7f;
        for (D3DVECTOR4 * v = &slots[run % 4].material.Diffuse; v <= &slots[run % 4].material.Emissive; v++) {
            if (gl.sub.PackColour(v) != plain.PackColour(v) ||
                gl.sub.scalePack((D3DVECTOR *)v) != plain.scalePack((D3DVECTOR *)v)) {
                printf("run %d: %08x and %08x packed, the game's %08x and %08x\n", run, gl.sub.PackColour(v),
                       gl.sub.scalePack((D3DVECTOR *)v), plain.PackColour(v), plain.scalePack((D3DVECTOR *)v));
                return 1;
            }
        }
        DWORD all[5] = {}, one[5] = {};
        if (gl.GetMaterialPart(run % 4, 0x20, all) != 0 || gl.GetMaterialPart(run % 4, 2, &one[1]) != 0) return 1;
        if (all[1] != one[1] || one[0] || one[2] || one[3] || one[4]) {
            printf("run %d: %08x from all, %08x alone\n", run, all[1], one[1]);
            return 1;
        }
    }
    puts("the specular colour alone is the one of all five, and the colours are the game's: 200000 materials");
    return 0;
}
'''


def check_the_game_makes_the_same_word():
    gl = shadow_text('MUSASHI/MGameGL.cpp')
    caps = shadow_text('MUSASHI/DeviceCaps.cpp')
    packers = [function_text(caps, 'DWORD CColourPacker::PackColour('),
               function_text(caps, 'DWORD CColourPacker::scalePack(')]
    plain = []
    for text, function in zip(packers, ('jet2_pack_colour', 'jet2_pack_colour3')):
        start = MATHS['packed_by'](function)
        assert text.count(start) == 1, f'no {function} in {text}'
        plain.append(text.replace(start, '').replace('CColourPacker::', 'PlainPacker::'))
    assert 'jet2' not in ''.join(plain), plain
    game = [*packers, *plain, function_text(gl, 'HRESULT __stdcall CMGameGL::GetMaterialPart(')]
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-material-', dir=cache) as folder:
        out = Path(folder)
        (out / 'game.inc').write_bytes('\n\n'.join(game).encode('latin-1'))
        (out / 'harness.cpp').write_text(HARNESS)
        subprocess.run(['g++', '-std=c++17', '-O1', '-ffp-contract=off', '-w', '-I', str(out),
                        '-I', str(TESTS / 'neon_shim'), '-I', str(TESTS.parents[1] / 'game'),
                        str(out / 'harness.cpp'), '-o', str(out / 'harness')], check=True)
        return subprocess.run([str(out / 'harness')]).returncode


if __name__ == '__main__':
    check_draw_mesh_3_reads_one_word()
    check_list_sorted_only_asks()
    sys.exit(check_the_game_makes_the_same_word())
