"""The game thread's small maths made cheaper (M44): config.PATCH_LISTS. Each edit keeps the game's values and writes;
tests/game/test_m44_maths.py runs each beside the game's code."""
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
     f'\treturn jet2_inside_volume((const float *)ref, (const float *)volume);{MARK}\n',
     1, 'the volume test without a call for each plane\'s difference and dot product'),
]

# --- CColourPacker: a material's colours (colour_pack.h) ---
COLOUR_PACK = (GAME / 'colour_pack.h').as_posix()
CAPS = 'MUSASHI/DeviceCaps.cpp'
CAPS_INCLUDE = '#include "GraphicsInitialize.hpp"\n'
PACK_4 = 'DWORD CColourPacker::PackColour(D3DVECTOR4 * v) {\n'
PACK_3 = 'DWORD CColourPacker::scalePack(D3DVECTOR * v) {\n'


def packed_by(function):
    return f'\tuint32_t jet2_packed;\n\tif ({function}(&v->x, &jet2_packed)) return jet2_packed;{MARK}\n'


GAME_EDITS += [
    (CAPS, CAPS_INCLUDE, CAPS_INCLUDE + f'#include "{COLOUR_PACK}"{MARK} colours packed in NEON\n', 1,
     'the header of the colours packed in NEON'),
    (CAPS, PACK_4, PACK_4 + packed_by('jet2_pack_colour'), 1, 'four numbers of a colour at once'),
    (CAPS, PACK_3, PACK_3 + packed_by('jet2_pack_colour3'), 1, 'three numbers of a colour at once'),
]

# --- MarkSeen: Jet2's table of regions in sight, read by the camera's region (seen_index.h) ---
SEEN = (GAME / 'seen_index.h').as_posix()
REGIONS = (GAME / 'region_boxes.h').as_posix()
STAGE = 'JSRF/Files/StageBin.cpp'
MARK_SEEN = 'static void MarkSeen(CStageRegions * regions, UINT r) {\n'
COUNT_LISTED = ('\tUINT listed = 0;\n'
                '\tfor (UINT n = 0; n < regions->visuals->count; n++) listed += '
                '((StageVisual *)regions->visuals->regions.p)[n].visibleCount;\n')

GAME_EDITS += [
    (STAGE, MARK_SEEN + COUNT_LISTED,
     f'#include "{SEEN}"{MARK} the seen regions by the camera\'s region\n'
     f'#include "{REGIONS}"{MARK} M79: the sum of their lists\' lengths, kept since the load\n' + MARK_SEEN +
     f'\tUINT listed = jet2_regions::listed<StageVisual>(regions->visuals);{MARK}\n'
     f'\tjet2_mark_seen(s_seen, regions->visuals->count, listed, r, regions->visible);{MARK} not the whole table\n'
     '\treturn;\n',
     1, 'the region\'s entries of the seen table, not all 1596'),
]
