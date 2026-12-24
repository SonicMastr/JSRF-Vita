"""The stage's sorted list is made by a job on another core (spec M35, game/stage_list.h): config.PATCH_LISTS. The
camera's draw passes start and end the job, StageBin::ListSorted takes its list, and a stage whose models change or go
ends it first."""
from pathlib import Path

HEADER = (Path(__file__).resolve().parent / 'stage_list.h').as_posix()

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


def host_edits():
    return []


GAME_EDITS = [
    (SORTED, LIST_FUNCTION,
     f'#include "{HEADER}"   // [jet2/port/game] the list made on another core (spec M35)\n' + LIST_FUNCTION,
     1, 'the list job reads the stage as this unit does'),
    (SORTED, LIST_END,
     LIST_END.replace('\treturn nearest;\n',
                      '\tjet2_list_compare(this, nearest);   // [jet2/port/game] counting: the job\'s the same?\n'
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
    (STAGE, RELEASE,
     'extern "C" void jet2_list_forget(void * stage);   // [jet2/port/game] game/stage_list.h\n' + RELEASE + FORGET,
     1, 'a model group is released while no job reads it'),
    (STAGE, DESTRUCTOR, DESTRUCTOR + FORGET, 1, 'a stage is let go while no job reads it'),
    (STAGE, LOAD_SET, LOAD_SET + FORGET, 1, 'a model set is loaded while no job reads the models'),
]
