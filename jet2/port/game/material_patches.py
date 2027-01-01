"""A material's packed colours are kept until the material is written (material_words.h, M81): config.PATCH_LISTS, after
stage_patches.py. tests/game/test_stage_material.py runs the game's functions with and without."""
from pathlib import Path

MARK = '   // [jet2/port/game]'
HEADER = (Path(__file__).resolve().parent / 'material_words.h').as_posix()
GL = 'MUSASHI/MGameGL.cpp'
MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'
GET = 'HRESULT __stdcall CMGameGL::GetMaterialPart(int index, UINT what, DWORD * out) {\n'
GET_ALL = '\t\tout[4] = *(DWORD *)&m->Power;\n'
SET = 'HRESULT __stdcall CMGameGL::SetMaterialPart(int index, UINT what, size_t data) {\n'
STORE = '\t\tg_materialSlots[index].material = material;\n'
FREE = '\t\tg_materialSlots[index].material = g_defaultMaterial;\n'
FREE_ONE_OF_ALL = '\t\t\t\tg_materialSlots[i].material = g_defaultMaterial;\n'
RELEASE = '\t\tVirtualFree(g_materialSlots, 0, 0x8000);\n'
STORE_FUNCTION = 'UINT __stdcall CMGameGL::StoreMaterial('
ASK_SPECULAR = '\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 2, &material[1]);\n'
MESH_3 = 'void DrawMesh3(Progress * progress, ProgressMesh * mesh) {\n'
WRITTEN = 'the slot is written: its words are not known any more'


def host_edits():
    return []


def written(text, slot):
    return (GL, text, f'{text}{text[:len(text) - len(text.lstrip())]}jet2_materials::forget({slot});{MARK}\n', 1,
            WRITTEN)


GAME_EDITS = [
    (GL, STORE_FUNCTION, f'#include "{HEADER}"{MARK} M81\n' + STORE_FUNCTION, 1, 'the materials\' words'),
    written(STORE, 'index'),
    written(FREE, 'index'),
    written(FREE_ONE_OF_ALL, 'i'),
    (GL, RELEASE, f'{RELEASE}\t\tjet2_materials::forget_all();{MARK}\n', 1, WRITTEN),
    (GL, SET, f'{SET}\tjet2_materials::forget((UINT)index);{MARK}\n', 1, WRITTEN),
    # all five words are made for whichever is asked for, and kept; a number past the slots is the game's spare slot
    (GL, GET, GET +
     f'\tif (jet2_materials::read((UINT)index, what, out)) return 0;{MARK}\n'
     '\tif (what < 0x20 && (UINT)index < g_materialSlotCount && (UINT)index < jet2_materials::kSlots) {\n'
     '\t\tDWORD jet2_all[5];\n'
     '\t\tthis->GetMaterialPart(index, 0x20, jet2_all);\n'
     '\t\tif (jet2_materials::read((UINT)index, what, out)) return 0;\n'
     '\t}\n', 1, 'the words kept'),
    (GL, GET_ALL,
     f'{GET_ALL}\t\tif ((UINT)index < g_materialSlotCount) jet2_materials::keep((UINT)index, out);{MARK}\n', 1,
     'the words kept'),
    (MESH_DRAW, MESH_3, f'#include "{HEADER}"{MARK} M81\n' + MESH_3, 1, 'the materials\' words'),
    (MESH_DRAW, ASK_SPECULAR,
     f'\t\t\tif (!jet2_materials::read((UINT)part->texture, 2, &material[1]))\n\t{ASK_SPECULAR}', 1,
     'the word kept, without a call'),
]
