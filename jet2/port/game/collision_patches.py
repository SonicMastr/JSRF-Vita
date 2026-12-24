"""The collision walks' triangle tests made cheaper (collision_far.h, M40): config.PATCH_LISTS, after game_patches.py,
whose walk asks some anchors stand next to. The game's own tests stay; a triangle wholly beyond one side of a query's
box is thrown out before them, in NEON. tests/game/test_collision_far.py runs the walks with and without these edits."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
HEADER = (GAME / 'collision_far.h').as_posix()
MANAGER = 'JSRF/Stage/CSysColiManager.cpp'
MARK = '   // [jet2/port/game]'
FAR = 'a triangle beyond the query is thrown out before its box is built'


def host_edits():
    return []


def lines(tabs, *text):
    return ''.join('\t' * tabs + line + '\n' for line in text)


GAME_EDITS = [
    # RunQueries: the stage's collision models, their vertices just transformed into the scratch pad
    (MANAGER, 'void CSysColiManager::RunQueries() {\n',
     f'#include "{HEADER}"   // jet2/port/game: far triangles thrown out in NEON\n'
     'void CSysColiManager::RunQueries() {\n'
     f'\tconst bool jet2_triangles = jet2_far::start();{MARK}\n', 1, FAR),
    (MANAGER,
     lines(7, 'TransformVertices(&this->transform, model->vertexCnt);', 'PopMatrix();'),
     lines(7, 'TransformVertices(&this->transform, model->vertexCnt);', 'PopMatrix();',
           '// [jet2/port/game] M40: triangles beyond the query box thrown out in NEON (collision_far.h)',
           'const jet2_far::Box jet2_box = jet2_far::box(&query->bounds.min.x, &query->bounds.max.x);',
           'CollisionTriangle * jet2_last = NULL;   // thrown out since the last record the game wrote',
           'const UINT jet2_before = this->stageResultCnt;',
           'jet2_far::transformed(model, model->vertexCnt);'), 1, FAR),
    (MANAGER,
     lines(8, 'if ((triangle->flags & query->mask & 0xFFFF) != 0) {') + lines(9, 'UINT index[3];'),
     lines(8, 'if ((triangle->flags & query->mask & 0xFFFF) != 0) {')
     + lines(9, 'const bool jet2_outside = jet2_triangles && jet2_far::stage_outside(&this->stageCollisionVertices[0].x, '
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
           'jet2_far::numbers.stage_kept++;' + MARK, 'jet2_far::numbers.differ += jet2_outside;') + lines(9, '}')
     + lines(8, '}') + lines(7, '}')
     + lines(7, 'if (jet2_last != NULL) {   // [jet2/port/game] the box the game left in the next free record',
             '\tjet2_far::stage_box(&this->stageCollisionQueryResults[this->stageResultCnt].bounds.min.x,',
             '\t                    &this->stageCollisionVertices[0].x, jet2_last->vertexIndices, jet2_last->flags);',
             '}',
             'jet2_far::numbers.models_empty += (this->stageResultCnt == jet2_before);'), 1, FAR),

    # CollectObjectTriangles: the objects' models, whose vertices are already posed
    (MANAGER,
     'void CSysColiManager::CollectObjectTriangles(CollisionQuery * query, ObjectModelNode * node, UINT collisionId, '
     'UINT objectNumber) {\n',
     'void CSysColiManager::CollectObjectTriangles(CollisionQuery * query, ObjectModelNode * node, UINT collisionId, '
     'UINT objectNumber) {\n'
     f'\tconst bool jet2_triangles = jet2_far::start();{MARK}\n', 1, FAR),
    (MANAGER,
     lines(3, 'D3DVECTOR * previous = model->vertices[(model->frame - 1) & 1];'),
     lines(3, 'D3DVECTOR * previous = model->vertices[(model->frame - 1) & 1];',
           'const jet2_far::Box jet2_box = jet2_far::box(&query->bounds.min.x, &query->bounds.max.x);' + MARK,
           'ObjectModelTriangle * jet2_last = NULL;   // thrown out since the last record the game wrote'), 1, FAR),
    (MANAGER,
     lines(5, 'UINT c = triangle->vertexC >> 16;'),
     lines(5, 'UINT c = triangle->vertexC >> 16;',
           'const bool jet2_outside = jet2_triangles && jet2_far::object_outside(&current[0].x, a, b, c, jet2_box);' + MARK,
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
]
