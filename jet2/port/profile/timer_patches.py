"""The per-class timers in the game's copy (config.PATCH_LISTS): every virtual call of the actor manager's update and
draw traversals is wrapped in game_hooks.h's JET2_ACTOR, the calls outside the actors in named parts, and the frame's
two phases. The anchors are the shadow tree's text (Jet2's x64 edits applied). Off unless JET2_ACTOR_TIMES=1."""
import re
from pathlib import Path

HOOKS = (Path(__file__).resolve().parent / 'game_hooks.h').as_posix()
INCLUDE = f'#include "{HOOKS}"   // jet2/port/profile\n'

ACTION = 'JSRF/Event/Action.cpp'
ACTMAN = 'JSRF/Event/ActMan.cpp'

ACTOR_CALL = re.compile(
    r'\blpAct->((?:Exec0|Exec1|DrawList)(?:Default|Event|CoveredPause|FreezeCam|UncoveredPause))\(([^()\n]*)\);')


def host_edits():
    return []


def time_actor_calls(text):
    """(the text with every virtual call on lpAct timed under its class, the number of calls)."""
    return ACTOR_CALL.subn(r'JET2_ACTOR(lpAct, lpAct->\1(\2));', text)


def time_draw_sorts(text):
    return re.subn(r'g_lpActMan->sortDrawList\(\);', 'JET2_SECTION("draw list sort", g_lpActMan->sortDrawList());',
                   text)


def part(name, call):
    return f'\tJET2_SECTION("{name}", {call});\n'


REGION_MANAGERS = ''.join(f'\t\tg_{name}Manager.calledDuringExec0Default();\n' for name in (
    'Portal', 'Teleporter', 'PlaneRegion', 'BoxRegion', 'DeathWarp', 'routeSection', 'ChallengeRegion'))
AFTER_QUERIES = ''.join(f'\t{name}.calledDuringExec();\n' for name in (
    'g_talkRegistry', 'g_pointRegistry', 'g_ExitNameRegionManager', 'g_RacePathManager', 'g_CameraRegionManager'))

GAME_EDITS = [
    (ACTION, '#include "ActSequence.hpp"\n', '#include "ActSequence.hpp"\n' + INCLUDE, 1, 'the timers'),
    (ACTMAN, '#include "ActSequence.hpp"\n', '#include "ActSequence.hpp"\n' + INCLUDE, 1, 'the timers'),
    (ACTMAN, '\tg_collisionManager.reset();\n', part('collision reset', 'g_collisionManager.reset()'), 1,
     'a part outside the actors'),
    (ACTMAN, REGION_MANAGERS, f'\t\tJET2_BEGIN("region managers");\n{REGION_MANAGERS}\t\tJET2_END();\n', 1,
     'a part outside the actors'),
    (ACTMAN, '\tg_collisionManager.calledDuringExec();\n',
     part('collision queries', 'g_collisionManager.calledDuringExec()'), 1, 'a part outside the actors'),
    (ACTMAN, '\tg_lpTagManager.calledDuringExec();\n' + AFTER_QUERIES,
     '\tJET2_BEGIN("tags, talk, points, exits, races, cameras");\n\tg_lpTagManager.calledDuringExec();\n'
     + AFTER_QUERIES + '\tJET2_END();\n', 1, 'a part outside the actors'),
    # A tick's update, its input read included; a tick left undrawn runs it too (HostSkipDraw).
    (ACTMAN, '\treadInput();\n\tTickRateInputRead();\n',
     '\tJET2_PHASE_BEGIN(JET2_UPDATE, "update");\n' + part('input', 'readInput()') + '\tTickRateInputRead();\n', 1,
     "the update phase's start"),
    (ACTMAN, '\tthis->ActionExec();\n\tif (this->m_bSkipDraw) s_hidden = TRUE;\n',
     '\tthis->ActionExec();\n\tJET2_PHASE_END();\n\tif (this->m_bSkipDraw) s_hidden = TRUE;\n', 1,
     "the update phase's end"),
    (ACTMAN, '\t\tthis->draw();\n',
     '\t\tJET2_PHASE_BEGIN(JET2_DRAW, "draw");\n\t\tthis->draw();\n\t\tJET2_PHASE_END();\n', 1, 'the draw phase'),
]

# (rewrite(text) -> (text, count), {file: the count it must give}, why)
GAME_REWRITES = [
    (time_actor_calls, {ACTION: 45, ACTMAN: 5}, 'each actor call timed under its class'),
    (time_draw_sorts, {ACTION: 5}, 'the draw list sort timed'),
]
