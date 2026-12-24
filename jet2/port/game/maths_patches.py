"""The game thread's small maths made cheaper (M44): config.PATCH_LISTS. Each edit keeps the game's values and writes;
the switches of profile/m44_maths_switches.cpp give the game's code back. tests/game/test_m44_maths.py runs both."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
MARK = '   // [jet2/port/game]'


def host_edits():
    return []


# --- someVecsDirectionCheck: the six-plane volume test (volume_inside.h) ---
VOLUME = (GAME / 'volume_inside.h').as_posix()
HELPERS = 'JSRF/Core/GameHelpers.cpp'
CHECK = 'BOOL someVecsDirectionCheck(D3DVECTOR * ref, D3DVECTOR * volume) {\n'

GAME_EDITS = [
    (HELPERS, CHECK,
     f'#include "{VOLUME}"{MARK} the volume test in one function\n' + CHECK +
     f'\tif (jet2_m44_volume_on()) return jet2_inside_volume((const float *)ref, (const float *)volume);{MARK}\n',
     1, 'the volume test without a call for each plane\'s difference and dot product'),
]
