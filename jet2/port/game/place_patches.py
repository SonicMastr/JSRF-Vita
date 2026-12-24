"""The walks over stage objects and pickups place and test an object with the matrix in registers (place_walks.h,
engine/MatrixStack.cpp). Each edit keeps the game's own statements beside the port's call, behind a switch: the draws
are the same either way."""
from pathlib import Path

HEADER = (Path(__file__).resolve().parent / 'place_walks.h').as_posix()

STAGE_SET = 'JSRF/Stage/CStageObjectSet.cpp'
BOUNCING = 'JSRF/Actor/CBouncingStageObjects.cpp'
FALLING = 'JSRF/Stage/FallingStageObjectsExec.cpp'
MOTION = 'JSRF/Stage/CMotionStageObjects.cpp'
PLAYER = 'JSRF/Player/CPlayer.cpp'
HELPERS = 'JSRF/Stage/StageObjectHelpers.cpp'
MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'


def host_edits():
    return []


def lines(tabs, *statements):
    """The statements as they stand in the game's text: each on its own line behind `tabs` tabs; a statement that
    begins with tabs is that much deeper."""
    return ''.join('\t' * tabs + statement + '\n' for statement in statements)


def both_ways(switch, tabs, port, game):
    """The port's statements while the switch is on, else the game's."""
    return (lines(tabs, f'if ({switch}()) {{   // [jet2/port/game]')
            + lines(tabs + 1, *port)
            + lines(tabs, '} else {')
            + lines(tabs + 1, *game)
            + lines(tabs, '}'))


def placed(rel, tabs, game, port, count, why):
    return (rel, lines(tabs, *game), both_ways('jet2_m50_place_on', tabs, port, game), count, why)


def include(rel, before, why):
    return (rel, before, f'#include "{HEADER}"   // [jet2/port/game]\n' + before, 1, why)


# ---- CStageObjectSet's draw list
def stage_chain(store):
    game = ['PushMatrix();',
            'SetTranslateTransformedCoord(&this->items[i].translation.x);',
            'RotateCoord(this->items[i].rotation, 0);',
            'ScaleCoord(this->items[i].placement.scale);']
    if store:
        game.append('StoreMatrix(this->items[i].poseMatrix);')
    port = ['jet2_push_placed(&this->items[i].translation.x, 0, this->items[i].rotation, 0, 0,',
            f'                 this->items[i].placement.scale, {"this->items[i].poseMatrix" if store else "0"});']
    return game, port


BILLBOARD = ['PushMatrix();',
             'SetTranslateTransformedCoord(this->items[i].model->meshes[k].nodeMatrix.m);',
             'IdentityRotate();',
             'TranslateTransformed(this->items[i].model->meshes[k].nodeMatrix.m);',
             'StoreMatrix(this->items[i].model->matrices[k].m);',
             'PopMatrix();']
BILLBOARD_PORT = ['jet2_billboard_bone(this->items[i].model->matrices[k].m,',
                  '                    this->items[i].model->meshes[k].nodeMatrix.m);']


def followed(rel, tabs, game, port, after, count, why):
    """As placed(), for a chain that is told from the chain with one statement more by what follows it."""
    old = lines(tabs, *game) + lines(tabs, after)
    return (rel, old, both_ways('jet2_m50_place_on', tabs, port, game) + lines(tabs, after), count, why)


# ---- CBouncingStageObjects
def bouncing_chain(store):
    game = ['PushMatrix();',
            'SetTranslateTransformedCoord(&this->objects[i].position.x);',
            'TranslateY(this->objects[i].lift * -1.0f);',
            'if (!(this->objects[i].data.flags & 0x20000000)) {',
            '\tRotateCoord(this->objects[i].placement.angles, 0);',
            '}',
            'RotateCoord(this->objects[i].angles, 0);',
            'RotateCoord(this->objects[i].extraAngles_MAYBE, 0);',
            'ScaleCoord(this->objects[i].scale);']
    if store:
        game.append('StoreMatrix(this->objects[i].matrix);')
    port = ['const float jet2_lift = this->objects[i].lift * -1.0f;',
            'jet2_push_placed(&this->objects[i].position.x, &jet2_lift,',
            '                 this->objects[i].data.flags & 0x20000000 ? 0 : this->objects[i].placement.angles,',
            '                 this->objects[i].angles, this->objects[i].extraAngles_MAYBE, this->objects[i].scale,',
            f'                 {"this->objects[i].matrix" if store else "0"});']
    return game, port


# ---- CFallingStageObjects
def falling_chain(store):
    game = ['PushMatrix();',
            'SetTranslateTransformedCoord(&this->objects[i].position.x);',
            'RotateCoord(this->objects[i].placement.angles, 0);',
            'RotateCoord(this->objects[i].angles, 0);',
            'ScaleCoord(this->objects[i].scale);']
    if store:
        game.append('StoreMatrix(this->objects[i].matrix);')
    port = ['jet2_push_placed(&this->objects[i].position.x, 0, this->objects[i].placement.angles,',
            '                 this->objects[i].angles, 0, this->objects[i].scale,',
            f'                 {"this->objects[i].matrix" if store else "0"});']
    return game, port


MOTION_CHAIN = ['PushMatrix();',
                'SetTranslateTransformedCoord(&this->objects[i].position.x);',
                'RotateCoord(this->objects[i].angles, 0);',
                'ScaleCoord(this->objects[i].scale);']
MOTION_PORT = ['jet2_push_placed(&this->objects[i].position.x, 0, this->objects[i].angles, 0, 0,',
               '                 this->objects[i].scale, 0);']

PICKUP_CHAIN = ['PushMatrix();',
                'SetTranslateTransformedCoord(&this->allocatedPickups[i].position.x);',
                'Scale(this->allocatedPickups[i].scale, this->allocatedPickups[i].scale, this->allocatedPickups[i].scale);']
PICKUP_PORT = ['const float jet2_scale[3] = {this->allocatedPickups[i].scale, this->allocatedPickups[i].scale,',
               '                             this->allocatedPickups[i].scale};',
               'jet2_push_placed(&this->allocatedPickups[i].position.x, 0, 0, 0, 0, jet2_scale, 0);']

# A pickup of the first pass that GetFadeInView would turn down is passed by before anything is placed: nothing but the
# matrix, the fade and the draw lies between the push and the pop.
PICKUP_PASSED = lines(5, 'continue;') + lines(4, '}') + lines(4, 'PushMatrix();')
PICKUP_PASSED_NEW = (lines(5, 'continue;') + lines(4, '}')
                     + lines(4, 'if (jet2_m50_cull_on()) {   // [jet2/port/game] out of view: nothing to place')
                     + lines(5, 'float jet2_z;',
                             'if (!jet2_translated_visible(&this->allocatedPickups[i].position.x, 5.0f, &jet2_z) ||',
                             '    jet2_z > 500.0f * DrawScale()) {',
                             '\tcontinue;',
                             '}')
                     + lines(4, '}')
                     + lines(4, 'PushMatrix();'))

# ---- the sphere tests
MODEL_TEST = ['TransformVertex(&sphere.x, &sphere.x);',
              '*out = sphere.z;',
              'if (g_pMGameGLInterface->SphereVisibility(&sphere)) {']
MODEL_TEST_NEW = (lines(1, 'BOOL jet2_seen;')
                  + both_ways('jet2_m50_cull_on', 1,
                              ['jet2_seen = jet2_transformed_visible(&sphere.x, out) != 0;'],
                              ['TransformVertex(&sphere.x, &sphere.x);',
                               '*out = sphere.z;',
                               'jet2_seen = g_pMGameGLInterface->SphereVisibility(&sphere) != 0;'])
                  + lines(1, 'if (jet2_seen) {'))

MESH_PLACED = ['PushMatrix();',
               'SetTranslateTransformedCoord(mesh->nodeMatrix.m);',
               'TransformVertex(&sphere.x, &mesh->sphere.x);',
               'if (flags & 0x80) {',
               '\tD3DVECTOR radius;',
               '\tradius.x = 0.0f;',
               '\tradius.y = 0.0f;',
               '\tradius.z = sphere.w;',
               '\tTransformNormal(&radius.x, &radius.x);',
               '\tsphere.w = vNorm(&radius);',
               '}',
               'PopMatrix();']
MESH_ASKED = 'const BOOL jet2_seen = g_pMGameGLInterface->SphereVisibility(&sphere) != 0;'
MESH_NEW = (lines(2, 'BOOL jet2_seen;')
            + both_ways('jet2_m50_cull_on', 2,
                        ['jet2_seen = jet2_node_visible(mesh->nodeMatrix.m, &mesh->sphere.x, sphere.w, flags & 0x80) != 0;'],
                        MESH_PLACED + [MESH_ASKED.replace('const BOOL ', '')]))

# ---- asking ahead: lines of the object four places on, which the walk reads when it gets there
ASKS = 'the walk asks for the lines it reads ahead of time'
ASK_ON = '\tconst bool jet2Asks = jet2_m50_ask_on() != 0;   // [jet2/port/game]\n'
LOOP = '\tfor (UINT i = 0; i < this->count; i++) {\n'


def ask(lines_read, array):
    return f'\t\tif (jet2Asks) jet2_ask<{lines_read}>(this->{array} + i + 4);   // [jet2/port/game]\n'


def item_lines(*fields):
    """The first line of a stage item and the lines of these fields."""
    return ', '.join(['0'] + [f'__builtin_offsetof(StageItem, {field})' for field in fields])


STAGE_EXEC = 'void CStageObjectSet::Exec0Default() {\n\tTICK_EVERY(this);\n'
STAGE_DRAW = 'void CStageObjectSet::DrawListDefault(unsigned phase) {\n'
# the falling objects' draw already asks for the region handle (game_patches.py)
FALLING_DRAW = ('void CFallingStageObjects::DrawListDefault(unsigned phase) {\n' + LOOP
                + '\t\tjet2_ask<136>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n')
ASK_EDITS = [
    (STAGE_SET, STAGE_EXEC + LOOP,
     f'#include "{HEADER}"   // [jet2/port/game]\n' + STAGE_EXEC + ASK_ON + LOOP
     + ask(item_lines('record.flags', 'regionHandle', 'motion'), 'items'), 1, ASKS),
    (STAGE_SET, STAGE_DRAW + LOOP,
     STAGE_DRAW + ASK_ON + LOOP + ask(item_lines('regionHandle', 'model'), 'items'), 1, ASKS),
    # state (8) and position (148)
    (FALLING, FALLING_DRAW,
     FALLING_DRAW.replace(LOOP, ASK_ON + LOOP) + ask('0, 148', 'objects'), 1, ASKS),
]

GAME_EDITS = [
    include(STAGE_SET, 'void CStageObjectSet::DrawListDefault(unsigned phase) {\n', 'the set\'s draw places in registers'),
    placed(STAGE_SET, 5, *stage_chain(False), 1, 'phase 0 places an item with one call'),
    placed(STAGE_SET, 6, *stage_chain(True), 2, 'phases 1, 2 and 7: an item of kind 0, its pose stored'),
    followed(STAGE_SET, 6, *stage_chain(False), 'this->items[i].model->Animate(this->items[i].motions[0], '
             'this->items[i].frameACopy);', 2, 'phases 1, 2 and 7: an item of another kind'),
    placed(STAGE_SET, 10, BILLBOARD, BILLBOARD_PORT, 1, 'phase 1: a bone of an item that faces the camera'),
    placed(STAGE_SET, 9, BILLBOARD, BILLBOARD_PORT, 1, 'phases 3 and 8: the same'),

    include(BOUNCING, 'void CBouncingStageObjects::DrawListDefault(unsigned phase) {\n', 'its draw places in registers'),
    placed(BOUNCING, 6, *bouncing_chain(True), 1, 'phases 2 and 7 place an object and keep its matrix'),
    followed(BOUNCING, 6, *bouncing_chain(False),
             'this->objects[i].visibility = TestModelVisible(this->objects[i].model, &this->objects[i].depth);', 1,
             'phase 1 places an object'),

    include(FALLING, 'void CFallingStageObjects::DrawListDefault(unsigned phase) {\n', 'its draw places in registers'),
    placed(FALLING, 5, *falling_chain(True), 1, 'phase 2 places an object and keeps its matrix'),
    followed(FALLING, 5, *falling_chain(False),
             'this->objects[i].visibility = TestModelVisible(this->objects[i].model, &this->objects[i].depth);', 1,
             'phase 1 places an object'),

    include(MOTION, 'void CMotionStageObjects::DrawListDefault(unsigned phase) {\n', 'its draw places in registers'),
    followed(MOTION, 5, MOTION_CHAIN, MOTION_PORT,
             'this->objects[i].visibility = TestModelVisible(this->objects[i].model, &this->objects[i].depth);', 1,
             'phase 1 places an object'),

    include(PLAYER, 'void PickupList::DrawListDefault(unsigned phase) {\n', 'the pickups\' draw places in registers'),
    (PLAYER, PICKUP_PASSED, PICKUP_PASSED_NEW, 1, 'a pickup out of view is passed by before its matrix'),
    placed(PLAYER, 4, PICKUP_CHAIN, PICKUP_PORT, 2, 'both phases place a pickup with one call'),

    include(HELPERS, 'int TestModelVisible(Progress * model, float * out) {\n', 'the model test in registers'),
    (HELPERS, lines(1, *MODEL_TEST), MODEL_TEST_NEW, 1, 'a model\'s sphere is transformed and tested in registers'),

    include(MESH_DRAW, 'BOOL IsMeshVisible(DWORD flags, ProgressMesh * mesh) {\n', 'the mesh test in registers'),
    (MESH_DRAW, lines(2, *MESH_PLACED) + lines(2, MESH_ASKED), MESH_NEW, 1,
     'a mesh\'s sphere is placed, transformed and tested with no matrix written'),
]

GAME_EDITS += ASK_EDITS
