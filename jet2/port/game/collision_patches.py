"""The collision walks' triangle tests made cheaper (collision_far.h, M40, and triangle_boxes.h, M78):
config.PATCH_LISTS, after game_patches.py, whose walk asks some anchors stand next to. The game's own tests stay. A
stage's triangles are first looked up by boxes kept since the stage was loaded, and a triangle wholly beyond one side of
a query's box is thrown out in NEON. tests/game/test_collision_far.py runs the walks with and without these edits, and
tests/game/test_triangle_boxes.py the loader."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
HEADER = (GAME / 'collision_far.h').as_posix()
BOXES_HEADER = (GAME / 'triangle_boxes.h').as_posix()
MANAGER = 'JSRF/Stage/CSysColiManager.cpp'
LOADER = 'JSRF/Files/WideFiles.cpp'
DOORS = 'JSRF/Mission/NetDoors.cpp'
MARK = '   // [jet2/port/game]'
FAR = 'a triangle beyond the query is thrown out before its box is built'
BOXES = 'the triangles near a query are found by boxes kept since the load'


def host_edits():
    return []


def lines(tabs, *text):
    return ''.join('\t' * tabs + line + '\n' for line in text)


GAME_EDITS = [
    # RunQueries: the stage's collision models, their vertices just transformed into the scratch pad
    (MANAGER, 'void CSysColiManager::RunQueries() {\n',
     f'#include "{HEADER}"   // jet2/port/game: far triangles thrown out in NEON\n'
     f'#include "{BOXES_HEADER}"   // jet2/port/game: and found by kept boxes\n'
     'void CSysColiManager::RunQueries() {\n', 1, FAR),
    (MANAGER,
     lines(7, 'TransformVertices(&this->transform, model->vertexCnt);', 'PopMatrix();'),
     lines(7, 'TransformVertices(&this->transform, jet2_near.vertices);' + MARK, 'PopMatrix();',
           '// [jet2/port/game] M40: triangles beyond the query box thrown out in NEON (collision_far.h)',
           'const jet2_far::Box jet2_box = jet2_far::box(&query->bounds.min.x, &query->bounds.max.x);',
           'CollisionTriangle * jet2_last = NULL;   // thrown out since the last record the game wrote',
           'const UINT jet2_before = this->stageResultCnt;',
           'jet2_far::transformed(model, jet2_near.vertices);'), 1, FAR),
    (MANAGER,
     lines(1, 'for (; query != NULL; query = query->next) {') + '\t\tfor (CollisionsEntry * entry',
     lines(1, 'for (; query != NULL; query = query->next) {')
     + lines(2, 'const jet2_boxes::Asked jet2_asked ='
             ' jet2_boxes::asked(&query->bounds.min.x, &query->bounds.max.x);' + MARK)
     + '\t\tfor (CollisionsEntry * entry', 1, BOXES),
    # (11999: stageResultCnt stops there, and what the game rejects afterwards is written into the last record)
    (MANAGER,
     lines(7, 'PushMatrix();', 'LoadMatrix(model->transform);',
           'this->transform.m_lpfSrc = (float *)model->vertices;'),
     lines(7, '// [jet2/port/game] M78: the triangles to look at, and the vertices they need (triangle_boxes.h)',
           'const jet2_boxes::Near jet2_near = jet2_boxes::look(*model, jet2_asked, query->mask,',
           '\tjet2_far::checking() || this->stageResultCnt + model->triangleCnt >= 11999);',
           'jet2_far::numbers.stage_boxed += model->triangleCnt - jet2_near.count;',
           'if (jet2_near.nothing) continue;',
           'PushMatrix();', 'LoadMatrix(model->transform);',
           'this->transform.m_lpfSrc = (float *)model->vertices + 4 * jet2_near.first;',
           'this->transform.m_lpfDst = (float *)this->stageCollisionVertices + 4 * jet2_near.first;'), 1, BOXES),
    (MANAGER,
     lines(7, 'for (UINT t = 0; t < model->triangleCnt; t++) {'),
     lines(7, 'for (UINT jet2_n = 0; jet2_n < jet2_near.count; jet2_n++) {' + MARK)
     + lines(8, 'const UINT t = jet2_near.list != NULL ? jet2_near.list[jet2_n] : jet2_n;'), 1, BOXES),
    (MANAGER,
     lines(8, 'if ((triangle->flags & query->mask & 0xFFFF) != 0) {') + lines(9, 'UINT index[3];'),
     lines(8, 'if ((triangle->flags & query->mask & 0xFFFF) != 0) {')
     + lines(9, 'const bool jet2_outside = jet2_far::stage_outside(&this->stageCollisionVertices[0].x, '
             'triangle->vertexIndices, triangle->flags, jet2_box);' + MARK,
             'if (jet2_outside && !jet2_far::checking()) {',
             '\tjet2_last = triangle;',
             '\tjet2_far::numbers.stage_out++;',
             '\tcontinue;',
             '}',
             'jet2_last = NULL;',
             'jet2_far::numbers.stage_full++;',
             'UINT index[3];'), 1, FAR),
    (MANAGER,
     lines(10, 'query->results.stageResultCnt++;', 'this->stageResultCnt++;') + lines(9, '}') + lines(8, '}')
     + lines(7, '}'),
     lines(10, 'query->results.stageResultCnt++;', 'this->stageResultCnt++;',
           'jet2_far::numbers.stage_kept++;' + MARK,
           'jet2_far::numbers.differ += jet2_outside || jet2_near.beyond(t);') + lines(9, '}')
     + lines(8, '}') + lines(7, '}')
     + lines(7, 'if (jet2_last != NULL) {   // [jet2/port/game] the box the game left in the next free record',
             '\tjet2_far::stage_box(&this->stageCollisionQueryResults[this->stageResultCnt].bounds.min.x,',
             '\t                    &this->stageCollisionVertices[0].x, jet2_last->vertexIndices, jet2_last->flags);',
             '}',
             'jet2_far::numbers.models_empty += (this->stageResultCnt == jet2_before);'), 1, FAR),

    # CollectObjectTriangles: the objects' models, whose vertices are already posed
    (MANAGER,
     lines(3, 'D3DVECTOR * previous = model->vertices[(model->frame - 1) & 1];'),
     lines(3, 'D3DVECTOR * previous = model->vertices[(model->frame - 1) & 1];',
           'const jet2_far::Box jet2_box = jet2_far::box(&query->bounds.min.x, &query->bounds.max.x);' + MARK,
           'ObjectModelTriangle * jet2_last = NULL;   // thrown out since the last record the game wrote'), 1, FAR),
    (MANAGER,
     lines(5, 'UINT c = triangle->vertexC >> 16;'),
     lines(5, 'UINT c = triangle->vertexC >> 16;',
           'const bool jet2_outside = jet2_far::object_outside(&current[0].x, a, b, c, jet2_box);' + MARK,
           'if (jet2_outside && !jet2_far::checking()) {',
           '\tjet2_last = triangle;',
           '\tjet2_far::numbers.object_out++;',
           '\tcontinue;',
           '}',
           'jet2_last = NULL;',
           'jet2_far::numbers.object_full++;'), 1, FAR),
    (MANAGER,
     lines(6, 'query->results.objectResultCnt++;', 'this->objectResultCnt++;') + lines(5, '}') + lines(4, '}')
     + lines(3, '}'),
     lines(6, 'query->results.objectResultCnt++;', 'this->objectResultCnt++;',
           'jet2_far::numbers.object_kept++;' + MARK, 'jet2_far::numbers.differ += jet2_outside;') + lines(5, '}')
     + lines(4, '}') + lines(3, '}')
     + lines(3, 'if (jet2_last != NULL) {   // [jet2/port/game] the box the game left in the next free record',
             '\tthis->TriangleBounds(&((ObjectCollisionTriangle *)((BYTE *)this->objectQueryResults +',
             '\t                                                   this->objectResultCnt * '
             'sizeof(ObjectCollisionTriangle)))->bounds,',
             '\t                     &current[jet2_last->vertexAB >> 16], &current[jet2_last->vertexAB & 0xFFFF],',
             '\t                     &current[jet2_last->vertexC >> 16]);',
             '}'), 1, FAR),

    # The step, timed and counted when a run asks for it
    (MANAGER,
     'void CSysColiManager::calledDuringExec() {\n\tthis->RunQueries();\n\tthis->QueryObjects();\n',
     'void CSysColiManager::calledDuringExec() {\n'
     f'\tjet2_far::begin_step();{MARK}\n'
     '\tthis->RunQueries();\n\tthis->QueryObjects();\n'
     f'\tjet2_far::end_step();{MARK}\n', 1, FAR),

    # The loader of a stage's file: behind the collision records, in their block, the boxes of every model's triangles
    (LOADER, '#include "../Stage/CSysColiManager.hpp"   // Collisions, GrindPath\n',
     '#include "../Stage/CSysColiManager.hpp"   // Collisions, GrindPath\n'
     f'#include "{BOXES_HEADER}"   // jet2/port/game: the boxes of the collision triangles\n', 1, BOXES),
    (LOADER, '\tUINT models = 0;\n\tfor (UINT i = 0; i < sets; i++) {\n\t\tCollisionModelGroupDisc s;\n',
     f'\tUINT models = 0;\n\tsize_t jet2_room = 31;{MARK} to start at a cache line\n'
     '\tfor (UINT i = 0; i < sets; i++) {\n\t\tCollisionModelGroupDisc s;\n', 1, BOXES),
    (LOADER, lines(3, 'models += s.modelCount;'),
     lines(3, 'models += s.modelCount;', 'for (UINT j = 0; j < s.modelCount; j++) {' + MARK)
     + lines(4, 'CollisionModelDisc jet2_model;', 'RdDisc(&jet2_model, base, s.models + j * sizeof(jet2_model));',
             'jet2_room += jet2_boxes::bytes(jet2_model.triangleCount);') + lines(3, '}'), 1, BOXES),
    (LOADER, 'models * sizeof(CollisionModel));\n', 'models * sizeof(CollisionModel) + jet2_room);\n', 1, BOXES),
    (LOADER, lines(1, 'CollisionModel * outModels = (CollisionModel *)(outSets + sets);'),
     lines(1, 'CollisionModel * outModels = (CollisionModel *)(outSets + sets);',
           'BYTE * jet2_boxes_at = (BYTE *)(((size_t)(outModels + models) + 31) & ~(size_t)31);' + MARK), 1, BOXES),
    (LOADER, lines(4, 'outModels->unused_0x6C = m.unused6C;'),
     lines(4, 'outModels->unused_0x6C = m.unused6C;',
           'jet2_boxes_at = jet2_boxes::make(*outModels, jet2_boxes_at);' + MARK), 1, BOXES),

    # Online, Jet2 changes a stage's collision after the load (its doors, and a stage set into another): no boxes there
    (DOORS, '#include "../Stage/CSysColiManager.hpp"\n',
     f'#include "../Stage/CSysColiManager.hpp"\n#include "{BOXES_HEADER}"   // jet2/port/game\n', 1, BOXES),
    (DOORS, lines(1, 'if (stage == NULL || !Online()) return;', 'int hall = HallIn(stage);'),
     lines(1, 'if (stage == NULL || !Online()) return;', 'jet2_boxes::forget(stage->GetCollisions());' + MARK,
           'int hall = HallIn(stage);'), 1, BOXES),
    (DOORS, lines(1, 'Collisions * all = (Collisions *)stage->GetCollisions();')
     + '\t// Its first model is the room',
     lines(1, 'Collisions * all = (Collisions *)stage->GetCollisions();', 'jet2_boxes::forget(all);' + MARK)
     + '\t// Its first model is the room', 1, BOXES),
]
