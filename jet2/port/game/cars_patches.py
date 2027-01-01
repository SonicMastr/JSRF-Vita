"""Work of the update that nobody sees or that is done twice: the cars (config.PATCH_LISTS). Each change keeps what the
game's logic reads, bit for bit; its test runs the game's text beside the changed one (tests/game)."""
from pathlib import Path

GAME = Path(__file__).resolve().parent


def include(header, why):
    return f'#include "{(GAME / header).as_posix()}"   // jet2/port/game: {why}\n'


def host_edits():
    return []


# --- CTrackCar::ContactSide (car_contact.h) ------------------------------------------------------------------------
# Every tick every car works out which side of the line to its next point it is on (LaneSide: three points of the
# tracks, each a search of the table and a curve's segment) and two directions, and reads them only for a stage
# contact in front of it. They now wait for the first contact that asks. tests/game/test_car_contact.py.
CAR = 'JSRF/Actor/CTrackCar.cpp'
CONTACT_SIGNATURE = 'UINT CTrackCar::ContactSide(ColliderResult ** results) {\n'
AIM = ('\tPushMatrix();\n'
       '\tIdentityMatrix();\n'
       '\tRotateY(this->angles[1] - 0xE38);\n'
       '\tTransformVertex(&left.x, &back.x);\n'
       '\tRotateY(0x1C71);\n'
       '\tTransformVertex(&right.x, &back.x);\n'
       '\tPopMatrix();\n')
SIDE = ('\tint side;\n'
        '\tif (!(this->spec.flags & 0x80000000)) {\n'
        '\t\tside = this->LaneSide();\n'
        '\t}\n')
CONTACT = 'a car works out its side of the line only when a contact asks for it'

CONTACT_EDITS = [
    (CAR, CONTACT_SIGNATURE, include('car_contact.h', 'the side of the line waits') + CONTACT_SIGNATURE, 1, CONTACT),
    (CAR, SIDE + AIM,
     '\tint side = 0;\n'
     '\t// [jet2/port/game] the side of the line and the two directions wait for the first contact that asks\n'
     '\tbool jet2SideKnown = false;\n'
     '\tbool jet2Aimed = false;\n'
     '\tif (!(this->spec.flags & 0x80000000) && !jet2_lane_side_can_wait((CCarGroup *)this->getParentAction())) {\n'
     '\t\tside = this->LaneSide();\n'
     '\t\tjet2SideKnown = true;\n'
     '\t}\n', 1, CONTACT),
    (CAR, '\t\tif (result->otherType == 0 || result->otherType == 1) {\n',
     '\t\tif (result->otherType == 0 || result->otherType == 1) {\n'
     '\t\t\tif (!jet2Aimed) {   // [jet2/port/game]\n'
     '\t\t\t\tjet2Aimed = true;\n'
     + ''.join('\t\t\t' + line for line in AIM.splitlines(keepends=True))
     + '\t\t\t}\n', 1, CONTACT),
    (CAR, '\t\t\t\tif (this->velocity.z * result->normal.x - this->velocity.x * result->normal.z < 0.0f) {\n',
     '\t\t\t\tif (!jet2SideKnown) {   // [jet2/port/game]\n'
     '\t\t\t\t\tjet2SideKnown = true;\n'
     '\t\t\t\t\tside = this->LaneSide();\n'
     '\t\t\t\t}\n'
     '\t\t\t\tif (this->velocity.z * result->normal.x - this->velocity.x * result->normal.z < 0.0f) {\n', 1, CONTACT),
]

# --- CCarGroup::PointOnTrack, the end of a track -------------------------------------------------------------------
# A track's table ends at its length less one, the furthest a point of it is asked for. The search answers that distance
# with the last point's own index, which is no segment: the curve ignored it and gave the beginning of the segment it
# had selected before, a place behind the car. So in the last second of every track (they end in the streets that lead
# out of a stage) the front wheels pointed backwards at times, and for the last tick the whole car did. The last point
# is the end of the last segment. tests/game/test_track_end.py.
GROUP = 'JSRF/Actor/CCarGroup.cpp'
END_EDITS = [
    (GROUP, '\t\tt = 0.0f;\n\t}\n\t__declspec(align(16)) D3DVECTOR point;\n',
     '\t\tt = 0.0f;\n\t}\n'
     '\tif (track->entryCount > 1 && segment >= (int)track->entryCount - 1) {   // [jet2/port/game]\n'
     '\t\tsegment = (int)track->entryCount - 2;\n'
     '\t\tt = 1.0f;\n'
     '\t}\n'
     '\t__declspec(align(16)) D3DVECTOR point;\n', 1, "a track's last point is the end of its last segment"),
]

# --- CSysColiManager::TransformModel (engine/GameLoops.cpp) ----------------------------------------------------------
# Every posed collision model (the cars', 80 a tick) read the matrix, the model's fields and its vertex list again for
# every vertex, moved a lane from NEON to the integer side to store it, and read the vertices back for their bounds.
# One NEON routine transforms them and takes their bounds; the same operations in the same order, the same bits.
COLLISION = 'JSRF/Stage/CSysColiManager.cpp'
POSE_LOOP = ('\t\tfor (UINT i = 0; i < model->vertexCnt; i++) {\n'
             '\t\t\tTransformVertex(&model->vertices[model->frame][i].x, &model->source[i].x);\n'
             '\t\t}\n'
             '\t\tthis->PointsBounds(&model->bounds, model->vertices[model->frame], model->vertexCnt);\n')
POSED = 'the posed vertices and their bounds in one NEON loop'

POSE_EDITS = [
    (COLLISION, 'void CSysColiManager::TransformModel(ObjectCollisionModel * model) {\n',
     'void jet2_pose_vertices(float * out, const float * source, uint32_t count, const float * matrix, '
     'float * out_min,\n                        float * out_max);\n'
     'void CSysColiManager::TransformModel(ObjectCollisionModel * model) {\n', 1, POSED),
    (COLLISION, POSE_LOOP,
     '\t\tjet2_pose_vertices(&model->vertices[model->frame]->x, &model->source->x, model->vertexCnt, '
     'GetCurrentMatrixPointer(),\n\t\t                   &model->bounds.min.x, &model->bounds.max.x);\n', 1, POSED),
]

# --- CSysColiManager::TestQueryPairs (collider_pairs.h) --------------------------------------------------------------
# Every pair of collider queries (80 cars have a sphere each, the moving ones a box) went to its test, which began with
# the masks and returned at once for most. The lists are read once into a table of the masks, and only the pairs the
# masks let through reach their test, in the game's order. tests/game/test_collider_pairs.py.
PAIRS_SIGNATURE = 'void CSysColiManager::TestQueryPairs() {\n\tthis->colliderResultCnt = 0;\n'
PAIRS = 'the pairs of colliders are picked by a table of their masks'

PAIR_EDITS = [
    (COLLISION, PAIRS_SIGNATURE,
     include('collider_pairs.h', 'the pairs of colliders by their masks') + PAIRS_SIGNATURE
     + '\t// [jet2/port/game] the pairs the masks let through; the game\'s walk when a list is longer than the table\n'
     '\tif (jet2_test_pairs(this, this->colliderSphereQueries, this->colliderCylinderQueries, '
     'this->colliderBoxQueries)) return;\n', 1, PAIRS),
]

GAME_EDITS = CONTACT_EDITS + END_EDITS + POSE_EDITS + PAIR_EDITS
