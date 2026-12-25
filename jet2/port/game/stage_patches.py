"""The stage's draw asks for less (spec M33), and the walk of its sorted objects asks for its lines ahead:
config.PATCH_LISTS."""

MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'
# DrawMesh3's ask, told apart from DrawMesh6's by the lines after it.
MESH_3_ASK = ('\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 0x20, material);\n'
              '\t\t\tUINT bits = material[1] >> 16 & 0xFF;\n'
              '\t\t\tUINT mode = bits & 0xF;\n'
              '\t\t\tUINT blend = bits >> 4 & 0xF;\n'
              '\t\t\tfloat params[4];\n')


# StageBin::ListSorted walks the objects of the visible regions (0x50 bytes each, in arrays) and reads each sorted one's
# model: in the m31r capture of 99th Street its 0.72 ms were almost all waits for those lines. The walk asks for them
# ahead of time; the hints change nothing it does.
SORTED = 'JSRF/Mission/TalkTriggers.cpp'
LIST_OBJECT = ('\t\t\t\tStageObject * object = &((StageObject *)((StageObjectGroup *)this->fileVisuals->groups.p)[i]'
               '.objects.p)[k];\n'
               '\t\t\t\tif (object->type == 1 && this->models[object->model].progress != NULL) {\n')
ASK_OBJECTS = ('\t\t\t\t// [jet2/port/game] ask for the fourth object on, and the model of the second\n'
               '\t\t\t\t__builtin_prefetch((const char *)object + 320);\n'
               '\t\t\t\t__builtin_prefetch((const char *)object + 352);\n'
               '\t\t\t\t__builtin_prefetch((const char *)object + 384);\n'
               '\t\t\t\tif (k + 2 < ((StageObjectGroup *)this->fileVisuals->groups.p)[i].count) {\n'
               '\t\t\t\t\t__builtin_prefetch(&this->models[object[2].model]);\n'
               '\t\t\t\t}\n')


def host_edits():
    return []


GAME_EDITS = [
    # GetMaterialPart packs all five values of a material, thirteen float to integer conversions, and DrawMesh3 reads
    # the second alone, the specular colour, three of them (tests/game/test_stage_material.py).
    (MESH_DRAW, MESH_3_ASK,
     MESH_3_ASK.replace(
         '\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 0x20, material);\n',
         '\t\t\t// [jet2/port/game] the one word read below\n'
         '\t\t\tg_pMGameGLInterface->GetMaterialPart(part->texture, 2, &material[1]);\n'),
     1, 'a material is packed as far as it is read'),
    (SORTED, LIST_OBJECT, LIST_OBJECT.replace('\n\t\t\t\tif (object', '\n' + ASK_OBJECTS + '\t\t\t\tif (object'), 1,
     'the walk asks for the lines it reads ahead of time'),
]
