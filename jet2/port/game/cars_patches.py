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

GAME_EDITS = list(CONTACT_EDITS)
