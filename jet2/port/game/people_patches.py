"""The pedestrians of a stage from a table (people.h), and their second pass's pose from the first's (pose_keep.h):
config.PATCH_LISTS. Each of CEffectList's walks takes the table when the list has one and stays the game's own loop
below it (a list too long for a table, or no memory). tests/game/test_people.py runs both."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
PEOPLE = (GAME / 'people.h').as_posix()
POSE_KEEP = (GAME / 'pose_keep.h').as_posix()
EFFECT_LIST = 'JSRF/Effect/CEffectList.cpp'
PROGRESS = 'JSRF/Mission/Progress.cpp'
WHY = 'a person that needs no drawing is not touched'
ONCE = 'a person drawn twice is posed once'
MARK = '   // [jet2/port/game]'

CONSTRUCTOR = 'CEffectList::CEffectList(CActBase * lpParent, eACTID ActID, eACTFLAG Flags, BYTE * table)\n'


def host_edits():
    return []


GAME_EDITS = [
    (EFFECT_LIST, CONSTRUCTOR,
     '#include "../../MUSASHI/MMath.hpp"   // FAbs, for people.h\n'
     f'#include "{PEOPLE}"   // jet2/port/game: the walks read a table\n' + CONSTRUCTOR, 1, WHY),
    (EFFECT_LIST, '\tthis->first = NULL;\n',
     '\tthis->first = NULL;\n\tthis->unused_0x48 = 0;' + MARK + ' no table yet\n', 1, WHY),
    (EFFECT_LIST, 'CEffectList::~CEffectList() {\n',
     'CEffectList::~CEffectList() {\n\tjet2_people_free(this);' + MARK + '\n', 1, WHY),
    (EFFECT_LIST, 'void CEffectList::Exec0Default() {\n\tTICK_EVERY(this);\n',
     'void CEffectList::Exec0Default() {\n\tTICK_EVERY(this);\n'
     '\tif (auto * people = jet2_people(this)) {' + MARK + '\n'
     '\t\tpeople->update(400.0f * DrawScale());\n\t\treturn;\n\t}\n', 1, WHY),
    (EFFECT_LIST, 'void CEffectList::Exec1Default() {\n',
     'void CEffectList::Exec1Default() {\n'
     '\tif (auto * people = jet2_people(this)) {' + MARK + '\n'
     '\t\tpeople->tryStart(400.0f * DrawScale());\n\t\treturn;\n\t}\n', 1, WHY),
    (EFFECT_LIST, '\t\tthis->m_fZ = 20.0f;\n\t\treturn;\n\t}\n',
     '\t\tthis->m_fZ = 20.0f;\n\t\treturn;\n\t}\n'
     '\tif (auto * people = jet2_people(this)) {' + MARK + '\n'
     '\t\tpeople->draw([](UINT kind) { return g_playerSnapshot->sharedObjects[kind]->secondMesh->sphere; },\n'
     '\t\t             [](D3DVECTOR4 * sphere) { return g_pMGameGLInterface->SphereVisibility(sphere); });\n'
     '\t\tg_pMGameGLInterface->SetBlendFunc(0x306, 0);\n'
     '\t\tpeople->drawShadows();\n'
     '\t\tg_pMGameGLInterface->SetBlendFunc(0x302, 0x303);\n'
     '\t\tpeople->drawSecondPass();\n'
     '\t\treturn;\n\t}\n', 1, WHY),
    (PROGRESS, 'void Progress::Animate(Motion * anim, float frame) {\n\tif (anim != 0) {\n'
     '\t\tDrawAnimated(this, this->meshes, anim, frame, 2);\n',
     f'#include "{POSE_KEEP}"   // jet2/port/game: a pose asked for again\n'
     'void Progress::Animate(Motion * anim, float frame) {\n\tif (anim != 0) {\n'
     '\t\tif (jet2_pose_keep.give(this->matrices, this->matrixCount, this, anim, frame,\n'
     '\t\t                        GetCurrentMatrixPointer())) return;' + MARK + '\n'
     '\t\tDrawAnimated(this, this->meshes, anim, frame, 2);\n'
     '\t\tjet2_pose_keep.take(this->matrices, this->matrixCount, this, anim, frame,\n'
     '\t\t                    GetCurrentMatrixPointer());' + MARK + '\n', 1, ONCE),
]
