"""The game thread's particles, pickups and stage objects made cheaper (object_walks.h): config.PATCH_LISTS. Each edit
keeps what the walk does; the switches of profile/m33_object_switches.cpp turn them off. tests/game/test_object_walks.py
runs the pickups' walks beside the game's."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
WALKS = (GAME / 'object_walks.h').as_posix()
PICKUP_VIEW = (GAME / 'pickup_view.h').as_posix()
PLAYER = 'JSRF/Player/CPlayer.cpp'
MARK = '   // [jet2/port/game]'
ASKS = 'the walk asks for the lines it reads ahead of time'
UNSEEN = 'a pickup out of view needs no matrix'


def host_edits():
    return []


# --- PickupList: an array of 84-byte pickups, walked by both Exec steps and both draw phases ---
# A pickup is read from 0 (position) to 60 (query.results) and written a little further; 8 places ahead is 21 lines.
PICKUP_ASK = 'if (jet2On) jet2_ask_element<0, 32, 64, 83>(this->allocatedPickups, i + 8, this->count);'
SHOWN_LOOP = ('\t\t\tfor (i = 0; i < this->count; i++) {\n',
              '\t\t\t\tif (this->allocatedPickups[i].visible == FALSE ||\n'
              '\t\t\t\t    !g_stageRegions.IsRegionMarked(this->allocatedPickups[i].regionHandle)) {\n'
              '\t\t\t\t\tcontinue;\n\t\t\t\t}\n')
PLACED = ('\t\t\t\tPushMatrix();\n'
          '\t\t\t\tSetTranslateTransformedCoord(&this->allocatedPickups[i].position.x);\n'
          '\t\t\t\tScale(this->allocatedPickups[i].scale, this->allocatedPickups[i].scale, '
          'this->allocatedPickups[i].scale);\n')

GAME_EDITS = [
    (PLAYER, 'void PickupList::Exec0Default() {\n',
     f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\nvoid PickupList::Exec0Default() {{\n', 1, ASKS),
    (PLAYER,
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     '\t\tif (this->allocatedPickups[i].visible && this->allocatedPickups[i].drawn) {\n',
     f'\tconst bool jet2On = jet2_m33_pickups_on() != 0;{MARK}\n'
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     f'\t\t{PICKUP_ASK}{MARK}\n'
     '\t\tif (this->allocatedPickups[i].visible && this->allocatedPickups[i].drawn) {\n', 1, ASKS),
    (PLAYER, 'void PickupList::Exec1Default() {\n\tfor (UINT i = 0; i < this->count; i++) {\n',
     'void PickupList::Exec1Default() {\n'
     f'\tconst bool jet2On = jet2_m33_pickups_on() != 0;{MARK}\n'
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     f'\t\t{PICKUP_ASK}{MARK}\n', 1, ASKS),
    (PLAYER, 'void PickupList::DrawListDefault(unsigned phase) {\n',
     f'#include "{PICKUP_VIEW}"   // jet2/port/game: the view test before the matrix\n'
     'void PickupList::DrawListDefault(unsigned phase) {\n'
     f'\tconst bool jet2On = jet2_m33_pickups_on() != 0;{MARK}\n', 1, UNSEEN),
    (PLAYER, ''.join(SHOWN_LOOP), f'{SHOWN_LOOP[0]}\t\t\t\t{PICKUP_ASK}{MARK}\n{SHOWN_LOOP[1]}', 2, ASKS),
    # phase 0: the models of cases 0 to 5 all ask GetFadeInView first and do nothing without its yes
    (PLAYER, PLACED + '\t\t\t\tswitch (this->allocatedPickups[i].type) {\n',
     f'\t\t\t\tif (jet2On && !jet2_pickup_in_view(&this->allocatedPickups[i].position.x)) continue;{MARK}\n'
     + PLACED + '\t\t\t\tswitch (this->allocatedPickups[i].type) {\n', 1, UNSEEN),
    # phase 1: only a drawn vs. item does anything between the push and the pop
    (PLAYER, PLACED + '\t\t\t\tif (this->allocatedPickups[i].type == 5 && this->allocatedPickups[i].drawn) {\n',
     '\t\t\t\tif (jet2On && !(this->allocatedPickups[i].type == 5 && this->allocatedPickups[i].drawn)) continue;'
     f'{MARK}\n'
     + PLACED + '\t\t\t\tif (this->allocatedPickups[i].type == 5 && this->allocatedPickups[i].drawn) {\n', 1, UNSEEN),
]
