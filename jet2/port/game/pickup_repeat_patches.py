"""M73 (pickup_repeat.h, pickup_repeat_game.h): a pickup drawn like the one before is played again from one record, in
the game's copy, config.PATCH_LISTS. Only the draw of phase 0 goes this way; with JET2_M73_REPEAT=0 each draw is the
game's."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
GLUE = (GAME / 'pickup_repeat_game.h').as_posix()
PLAYER = 'JSRF/Player/CPlayer.cpp'
MARK = '   // [jet2/port/game]'
WHY = 'M73: a pickup like the one before, played again'
TABS = '\t' * 7
# the last line of DrawListDefault's comment
LAST_COMMENT = '// Case 5 tests the fade of model 0 but draws model 12, as in the original.\n'


def host_edits():
    return []


def draw(model, motion):
    """The draw of one case of phase 0, as the game writes it."""
    return (f'{TABS}g_miscFile1Pointers[{model}]->Draw(g_miscFile4Pointers[{motion}], '
            'this->allocatedPickups[i].model0Frame);\n')


def repeated(model, motion):
    return (f'{TABS}jet2_pickup_draw(g_miscFile1Pointers[{model}], g_miscFile4Pointers[{motion}], '
            f'this->allocatedPickups[i].model0Frame);{MARK}\n')


# (model, motion) of the six cases; the third, the types 2 and 3, is written twice
DRAWS = [((0, 0), 1), ((1, 0), 1), ((3, 2), 2), ((2, 1), 1), ((12, 5), 1)]

GAME_EDITS = [
    # on the comment above the function: place_patches.py's include anchors on the function's own line
    (PLAYER, LAST_COMMENT,
     LAST_COMMENT + '#include "../Mission/Progress.hpp"\n#include "../Mission/ProgressMeshDraw.hpp"\n'
     '#include "../../MUSASHI/CVertexBuffer.hpp"\n'
     f'#include "{GLUE}"   // jet2/port/game: M73\n', 1, WHY),
    (PLAYER, '\t\t\tg_pMGameGLInterface->SetAlphaTestEnable(FALSE);\n',
     f'\t\t\tg_pMGameGLInterface->SetAlphaTestEnable(FALSE);\n\t\t\tjet2_pickup_begin();{MARK}\n', 1, WHY),
    *[(PLAYER, draw(*key), repeated(*key), count, WHY) for key, count in DRAWS],
]
