"""The stage's draw asks for less (spec M33): config.PATCH_LISTS. Each change has a switch of
calls/stage_switches.cpp."""

MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'
DRAW_MESH_3 = 'void DrawMesh3(Progress * progress, ProgressMesh * mesh) {\n'
# DrawMesh3's ask, told apart from DrawMesh6's by the lines after it.
MESH_3_ASK = ('\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 0x20, material);\n'
              '\t\t\tUINT bits = material[1] >> 16 & 0xFF;\n'
              '\t\t\tUINT mode = bits & 0xF;\n'
              '\t\t\tUINT blend = bits >> 4 & 0xF;\n'
              '\t\t\tfloat params[4];\n')


def host_edits():
    return []


GAME_EDITS = [
    (MESH_DRAW, DRAW_MESH_3,
     'extern "C" int jet2_material_alone(void);   // [jet2/port/game] jet2/port/calls/stage_switches.cpp\n'
     + DRAW_MESH_3, 1, 'whether a part asks for one word of its material'),
    # GetMaterialPart packs all five values of a material, thirteen float to integer conversions, and DrawMesh3 reads
    # the second alone, the specular colour, three of them (tests/game/test_stage_material.py).
    (MESH_DRAW, MESH_3_ASK,
     MESH_3_ASK.replace(
         '\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 0x20, material);\n',
         '\t\t\tif (jet2_material_alone()) {   // [jet2/port/game] the one word read below\n'
         '\t\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 2, &material[1]);\n'
         '\t\t\t} else {\n'
         '\t\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 0x20, material);\n'
         '\t\t\t}\n'), 1, 'a material is packed as far as it is read'),
]
