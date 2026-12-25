"""The stage's sorted list is made by a job on another core (M35, game/stage_list.h): config.PATCH_LISTS. The
camera's draw passes start and end the job, StageBin::ListSorted takes its list, the stage's draws take its matrices and
mesh answers, and a stage whose models change or go ends it first. A model's meshes get their boxes when it loads and
lose them when it goes (M68, mesh_boxes.h)."""
from pathlib import Path

HEADER = (Path(__file__).resolve().parent / 'stage_list.h').as_posix()
KNOWN = (Path(__file__).resolve().parent / 'stage_list_known.h').as_posix()
SKIP = (Path(__file__).resolve().parent / 'stage_list_skip.h').as_posix()

SORTED = 'JSRF/Mission/TalkTriggers.cpp'
LIST_FUNCTION = 'float StageBin::ListSorted() {\n'
LIST_END = '\tRadixPass(24);\n\treturn nearest;\n}'
# after the list is emptied, before the walk (stage_patches.py's asks stand above and in the walk: they stay for it)
LIST_WALK = '\tthis->drawCount = 0;\n\tfloat nearest = 10000.0f;\n'
ACT_MAN = 'JSRF/Event/ActMan.cpp'
DRAW_MANY = 'void CActMan::drawMany(eACTFLAG flagFilterAll, BOOL bTranslated) {\n'
STAGE = 'JSRF/Files/StageBin.cpp'
RELEASE = 'void StageBin::ReleaseGroup(int group) {\n'
DESTRUCTOR = 'StageBin::~StageBin() {\n'
LOAD_SET = 'void StageBin::LoadModelSet(UINT modelSet, UINT * record) {\n'
FORGET = '\tjet2_list_forget(this);   // [jet2/port/game] the list job reads the models: it ends first\n'
DRAW_SORTED = 'void StageBin::DrawSorted() {\n\tStageDraw * draw = this->drawList;\n'
# in LoadModelSet, where a new model is whole; in ReleaseGroup, where one goes
MODEL_MADE = 'this->models[model].refs = 1;\n'
MODEL_GOES = 'delete this->models[model].progress;\n'
MULTIPLY = '\t\tPushMatrix();\n\t\tMultiMatrix(draw->object->matrix);\n'
# DrawStatic's and DrawTransparent's walks of the objects under the view, up to the push of an object's draw
GROUPS = ('\tfor (UINT i = 0; i < this->fileVisuals->count; i++) {\n\t\tif (IsRegionVisible(&g_stageRegions, i)) {\n')
OBJECT = ('\t\t\t\tStageObject * object = &((StageObject *)((StageObjectGroup *)this->fileVisuals->groups.p)[i]'
          '.objects.p)[k];\n')
GROUP_COUNT = '((StageObjectGroup *)this->fileVisuals->groups.p)[i].count; k++) {\n'


def walk_edit(type_of_object, k_declared, why):
    head = (GROUPS + f'\t\t\tfor ({k_declared}k = 0; k < ' + GROUP_COUNT + OBJECT +
            f'\t\t\t\tif (object->type == {type_of_object}) {{\n')
    return (STAGE, head + '\t\t\t\t\tPushMatrix();\n',
            f'\tjet2_list_static_begin(this, {type_of_object});   // [jet2/port/game] the answers made on another core\n'
            '\tunsigned jet2_owed = 0;\n'
            + head +
            '\t\t\t\t\tif (jet2_list_static_left_out(this, object, &jet2_owed)) continue;   // [jet2/port/game]\n'
            '\t\t\t\t\tjet2_list_pay(&jet2_owed);\n'
            '\t\t\t\t\tPushMatrix();\n'
            '\t\t\t\t\tjet2_list_static_known(this, object);\n',
            1, why)


# the draw of one of those objects and the end of the walk, told apart by what follows
def walk_end_edit(after, why):
    draw = '\t\t\t\t\t\tthis->models[object->model].progress->Draw(0, 0);\n'
    end = '\t\t\t\t\t}\n\t\t\t\t\tPopMatrix();\n\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n'
    return (STAGE, draw + end + after,
            draw + '\t\t\t\t\t\tjet2_list_draw_done();   // [jet2/port/game]\n' + end +
            '\tjet2_list_pay(&jet2_owed);   // [jet2/port/game] what the last objects left out owe\n' + after,
            1, why)


# the object's draw and the end of DrawSorted's loop
DRAWN = ('\t\t\tthis->models[draw->object->model].progress->Draw(0, 0);\n'
         '\t\t}\n\t\tPopMatrix();\n\t}\n')
DRAWN_NEW = ('\t\t\tthis->models[draw->object->model].progress->Draw(0, 0);\n'
             '\t\t\tjet2_list_draw_done();   // [jet2/port/game]\n'
             '\t\t}\n\t\tPopMatrix();\n\t}\n'
             '\tjet2_list_pay(&jet2_owed);   // [jet2/port/game] what the last objects left out owe\n')
MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'
VISIBLE = 'BOOL IsMeshVisible(DWORD flags, ProgressMesh * mesh) {\n\tif (flags & 0x08) {\n'
MESH_TEST = '\t\tif (!g_pMGameGLInterface->SphereVisibility(&sphere)) {\n\t\t\treturn FALSE;\n\t\t}\n'
MESH4_TEST = ('\tsphere.w = mesh->sphere.w;\n\tTransformVertex(&sphere.x, &sphere.x);\n'
              '\tif (!g_pMGameGLInterface->SphereVisibility(&sphere)) {\n\t\treturn;\n\t}\n')
PART_TEST = '\t\tif (part->partSphere != NULL) {\n\t\t\tfloat * source = (float *)part->partSphere;\n'
PART_ASKED = '\t\t\tvisible = g_pMGameGLInterface->SphereVisibility((D3DVECTOR4 *)centre);\n'


def host_edits():
    return []


GAME_EDITS = [
    (SORTED, LIST_FUNCTION,
     f'#include "{HEADER}"   // [jet2/port/game] the list made on another core (M35)\n' + LIST_FUNCTION,
     1, 'the list job reads the stage as this unit does'),
    (SORTED, LIST_END,
     LIST_END.replace('\treturn nearest;\n',
                      '\tjet2_list_compare(this, nearest);   // [jet2/port/game] checking: the job\'s the same?\n'
                      '\treturn nearest;\n'),
     1, 'the job\'s list is compared with the game\'s'),
    (SORTED, LIST_WALK,
     LIST_WALK + '\tif (jet2_list_take(this, &nearest)) return nearest;   // [jet2/port/game] the job\'s list\n',
     1, 'the list made on another core takes the walk\'s and the sort\'s place'),
    (ACT_MAN, DRAW_MANY,
     'extern "C" void jet2_list_begin(unsigned filter);   // [jet2/port/game] the stage\'s list job (stage_list.h)\n'
     'extern "C" void jet2_list_end(void);\n'
     'struct Jet2ListScope {\n'
     '\tJet2ListScope(unsigned filter) { jet2_list_begin(filter); }\n'
     '\t~Jet2ListScope() { jet2_list_end(); }\n'
     '};\n'
     + DRAW_MANY
     + '\tJet2ListScope jet2List((unsigned)flagFilterAll);   // [jet2/port/game] the camera\'s view is on top\n',
     1, 'a camera\'s draw passes start the list job and wait for it at their end'),
    (STAGE, DRAW_SORTED,
     'extern "C" void jet2_list_draw_begin(void * stage);   // [jet2/port/game] game/stage_list.h\n'
     'extern "C" void jet2_list_matrix(void * stage, void * entry);\n'
     f'#include "{SKIP}"   // [jet2/port/game] objects that draw nothing are left out\n'
     + DRAW_SORTED +
     '\tjet2_list_draw_begin(this);   // [jet2/port/game] the matrices made on another core\n'
     '\tunsigned jet2_owed = 0;       // [jet2/port/game] what the objects left out would have left behind\n',
     1, 'DrawSorted may take the list job\'s matrices'),
    (STAGE, MULTIPLY,
     '\t\tif (jet2_list_left_out(this, draw, &jet2_owed)) continue;   // [jet2/port/game] it draws nothing\n'
     '\t\tjet2_list_pay(&jet2_owed);\n'
     '\t\tPushMatrix();\n\t\tjet2_list_matrix(this, draw);   // [jet2/port/game] MultiMatrix, or the job\'s product\n',
     1, 'the product of the view and the object\'s matrix, made by the job'),
    (STAGE, DRAWN, DRAWN_NEW, 1, 'the mesh answers are this object\'s only, and the last left out pay'),
    walk_edit(0, '', 'DrawStatic takes the list job\'s answers, and leaves out what draws nothing'),
    walk_end_edit('\tNetDoorsHalls(this);\n', 'the doors after the static objects see what those left out would leave'),
    walk_edit(3, 'UINT ', 'DrawTransparent takes the list job\'s answers, and leaves out what draws nothing'),
    walk_end_edit('\tif (g_specularEnable != FALSE) {\n', 'what the transparent objects left out owe is paid'),
    (MESH_DRAW, VISIBLE,
     f'#include "{KNOWN}"   // [jet2/port/game] the answers made on another core (M35)\n'
     + VISIBLE +
     '\t\tconst Jet2MeshAnswer * jet2_answer = jet2_known_mesh(mesh, 2);   // [jet2/port/game] the job\'s\n'
     '\t\tif (jet2_answer != NULL && jet2_known_meshes.flags != flags) jet2_answer = NULL;\n'
     '\t\tif (jet2_answer != NULL && !jet2_known_meshes.check) return jet2_answer->visible;\n',
     1, 'the mesh\'s frustum test was made by the list job'),
    (MESH_DRAW, MESH_TEST,
     '\t\tconst BOOL jet2_seen = g_pMGameGLInterface->SphereVisibility(&sphere) != 0;\n'
     '\t\tif (jet2_answer != NULL && !jet2_answer->boxed && jet2_answer->visible != jet2_seen) {\n'
     '\t\t\tjet2_list_mesh_differs();   // [jet2/port/game]\n'
     '\t\t}\n'
     '\t\tif (!jet2_seen) {\n\t\t\treturn FALSE;\n\t\t}\n',
     1, 'checking: the job\'s answer against the test\'s'),
    (MESH_DRAW, MESH4_TEST,
     '\tsphere.w = mesh->sphere.w;\n'
     '\tconst Jet2MeshAnswer * jet2_answer = jet2_known_mesh(mesh, 6);   // [jet2/port/game] the job\'s\n'
     '\tif (jet2_answer != NULL && !jet2_known_meshes.check) {\n'
     '\t\tif (!jet2_answer->visible) return;\n'
     '\t} else {\n'
     '\t\tTransformVertex(&sphere.x, &sphere.x);\n'
     '\t\tconst BOOL jet2_seen = g_pMGameGLInterface->SphereVisibility(&sphere) != 0;\n'
     '\t\tif (jet2_answer != NULL && !jet2_answer->boxed && jet2_answer->visible != jet2_seen) {\n'
     '\t\t\tjet2_list_mesh_differs();\n'
     '\t\t}\n'
     '\t\tif (!jet2_seen) {\n\t\t\treturn;\n\t\t}\n'
     '\t}\n',
     1, 'the mesh\'s frustum test was made by the list job'),
    (MESH_DRAW, PART_TEST,
     '\t\tif (part->partSphere != NULL && jet2_answer != NULL && jet2_answer->parts_known && !jet2_known_meshes.check) {\n'
     '\t\t\tvisible = jet2_known_part(jet2_answer, i);   // [jet2/port/game] the job\'s\n'
     '\t\t} else if (part->partSphere != NULL) {\n\t\t\tfloat * source = (float *)part->partSphere;\n',
     1, 'each part\'s frustum test was made by the list job'),
    (MESH_DRAW, PART_ASKED,
     PART_ASKED +
     '\t\t\tif (jet2_answer != NULL && jet2_answer->parts_known &&\n'
     '\t\t\t    jet2_known_part(jet2_answer, i) != (visible != 0)) jet2_list_mesh_differs();   // [jet2/port/game]\n',
     1, 'checking: the job\'s answer against the test\'s'),
    (STAGE, RELEASE,
     'extern "C" void jet2_list_forget(void * stage);   // [jet2/port/game] game/stage_list.h\n'
     'extern "C" void jet2_list_boxes_keep(void * progress, const void * nodes);\n'
     'extern "C" void jet2_list_boxes_forget(void * progress);\n' + RELEASE + FORGET,
     1, 'a model group is released while no job reads it'),
    (STAGE, DESTRUCTOR, DESTRUCTOR + FORGET, 1, 'a stage is let go while no job reads it'),
    (STAGE, LOAD_SET, LOAD_SET + FORGET, 1, 'a model set is loaded while no job reads the models'),
    (STAGE, MODEL_MADE,
     MODEL_MADE + '\t\t\t\tjet2_list_boxes_keep(this->models[model].progress, node);   // [jet2/port/game] M68\n',
     1, 'a new model\'s meshes get their boxes'),
    (STAGE, MODEL_GOES,
     'jet2_list_boxes_forget(this->models[model].progress);   // [jet2/port/game] M68\n\t\t\t\t\t\t' + MODEL_GOES,
     1, 'a model\'s boxes go with it'),
]
