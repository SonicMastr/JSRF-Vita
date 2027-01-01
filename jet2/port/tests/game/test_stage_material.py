"""DrawMesh3 asks a part's material for the one word it reads, the specular colour (game/stage_patches.py): that it reads
no other, and that the game's GetMaterialPart makes the same word when asked for it alone as when asked for all five.
The game's two colour packers make the words they made without their NEON start (game/maths_patches.py, colour_pack.h).
The words kept for a material (game/material_patches.py, material_words.h) are those the game makes, whatever wrote it.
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
MATERIAL = runpy.run_path(str(TESTS.parents[1] / 'game' / 'material_patches.py'))   # applied after STAGE's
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
    assert 'jet2_materials::read((UINT)part->texture, 2, &material[1])' in asked, asked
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
#include "material_words.h"
#define __stdcall
typedef uint32_t DWORD, UINT, HRESULT;
typedef int BOOL;
struct D3DVECTOR { float x, y, z; };
struct D3DVECTOR4 { float x, y, z, w; };
struct D3DMATERIAL8 { D3DVECTOR4 Diffuse, Ambient, Specular, Emissive; float Power; };
struct MaterialSlot { D3DMATERIAL8 material; DWORD inUse; };
struct PackedMaterial { DWORD diffuse, specular, ambient, emissive; float power; };
static inline int rint_(float x) {   // CVTSS2SI: 80000000h past an int and for a NaN
    return x >= -2147483648.0f && x < 2147483648.0f ? static_cast<int>(lrintf(x)) : INT32_MIN;
}
#define rint rint_
struct CColourPacker { DWORD PackColour(D3DVECTOR4 * v); DWORD scalePack(D3DVECTOR * v); };
struct PlainPacker { DWORD PackColour(D3DVECTOR4 * v); DWORD scalePack(D3DVECTOR * v); };   // the game's, unedited
static MaterialSlot * g_materialSlots;
static UINT g_materialSlotCount;
static D3DMATERIAL8 g_defaultMaterial;
static MaterialSlot s_spare;
static MaterialSlot * Slot(UINT index) { return index < g_materialSlotCount ? &g_materialSlots[index] : &s_spare; }
static void unpack4(D3DVECTOR4 * v, size_t c) {
    *v = {(c >> 16 & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c & 255) / 255.0f, (c >> 24 & 255) / 255.0f};
}
static void unpack3(D3DVECTOR * v, size_t c) {
    *v = {(c >> 16 & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c & 255) / 255.0f};
}
static BOOL IsSameMaterial(DWORD * a, DWORD * b, UINT) { return memcmp(a, b, sizeof(D3DMATERIAL8)) == 0; }
static void VirtualFree(void *, int, int) {}
struct CMGameGL {
    CColourPacker sub;
    PlainPacker plain;
    int setMaterial(UINT) { return 0; }
    HRESULT GetMaterialPart(int index, UINT what, DWORD * out);
    HRESULT PlainMaterialPart(int index, UINT what, DWORD * out);   // the game's, unedited
    HRESULT SetMaterialPart(int index, UINT what, size_t data);
    UINT StoreMaterial(UINT index, float * data, UINT flags);
    HRESULT FreeMaterial(UINT index);
    HRESULT FreeMaterials(int index);
    void FreeMaterialSlots();
};
#include "game.inc"
// The slots written in every way the game has, and asked about in between, one of them past the last.
static int written_and_asked() {
    static MaterialSlot slots[8];
    std::mt19937 random(81);
    std::uniform_real_distribution<float> colour(-0.5f, 1.5f);
    CMGameGL gl;
    const UINT parts[] = {1, 2, 4, 8, 0x10, 0x20};
    long answered = 0;
    for (int run = 0; run < 400000; run++) {
        if (run % 50000 == 0) {
            gl.FreeMaterialSlots();
            g_materialSlots = slots, g_materialSlotCount = 8 - run / 50000 % 3;
        }
        const int index = (int)(random() % 10) - 1;   // 8 and -1: the spare slot
        union { float f[17]; DWORD word[17]; } data;
        for (float & f : data.f) f = random() % 500 ? colour(random) : std::nanf("");
        PackedMaterial packed = {random(), random(), random(), random(), colour(random)};
        switch (random() % 16) {
        case 0: gl.SetMaterialPart(index, parts[random() % 5], random()); break;
        case 1: gl.SetMaterialPart(index, 0x20, (size_t)&packed); break;
        case 2: gl.SetMaterialPart(index, 0x100, (size_t)&data); break;
        case 3: gl.StoreMaterial((UINT)index, (float *)&packed, random() % 4); break;
        case 4: gl.StoreMaterial((UINT)index, data.f, 0x100 | random() % 4); break;
        case 5: if (random() % 8) gl.FreeMaterial((UINT)index); else gl.FreeMaterials(random() % 2 ? index : -1); break;
        }
        const int about = (int)(random() % 10) - 1;
        const UINT what = random() % 30 ? parts[random() % 6] : random() % 2 ? 3 : 0x100;
        DWORD game[17] = {}, port[17] = {}, known[17] = {};
        const bool read = jet2_materials::read((UINT)about, what, known);
        const HRESULT game_says = gl.PlainMaterialPart(about, what, game);
        const HRESULT port_says = gl.GetMaterialPart(about, what, port);
        if (game_says != port_says || memcmp(game, port, sizeof game) || (read && memcmp(game, known, sizeof game))) {
            printf("run %d: part %x of slot %d: %08x, the game's %08x\n", run, what, about, port[0], game[0]);
            return 1;
        }
        answered += read;
    }
    if (answered < 100000) return printf("only %ld from the words kept\n", answered), 1;
    printf("the words kept are the game's: 400000 asked, %ld of them known\n", answered);
    return 0;
}

int main() {
    if (written_and_asked()) return 1;
    static MaterialSlot slots[4];
    g_materialSlots = slots, g_materialSlotCount = 4;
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
        jet2_materials::forget(run % 4);
        if (gl.PlainMaterialPart(run % 4, 0x20, all) != 0 || gl.GetMaterialPart(run % 4, 2, &one[1]) != 0) return 1;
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
    unedited = gl
    for name, old, new, count, why in reversed(MATERIAL['GAME_EDITS']):
        if name == MATERIAL['GL']:
            assert unedited.count(new) == count, why
            unedited = unedited.replace(new, old)
    asked = function_text(unedited, 'HRESULT __stdcall CMGameGL::GetMaterialPart(')
    assert 'jet2' not in asked, asked
    game = [*packers, *plain, asked.replace('GetMaterialPart', 'PlainMaterialPart').replace('sub.', 'plain.'),
            *(function_text(gl, signature) for signature in (
                'HRESULT __stdcall CMGameGL::GetMaterialPart(', 'HRESULT __stdcall CMGameGL::SetMaterialPart(',
                'UINT __stdcall CMGameGL::StoreMaterial(', 'HRESULT CMGameGL::FreeMaterial(',
                'HRESULT __stdcall CMGameGL::FreeMaterials(', 'void CMGameGL::FreeMaterialSlots('))]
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
