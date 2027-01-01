"""The stage's regions found by boxes kept since the load, and answers remembered (region_boxes.h, M79):
config.PATCH_LISTS.
tests/game/test_region_boxes.py runs the functions beside the game's, on the disc's stages when there is a disc."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
MARK = '   // [jet2/port/game]'
HEADER = (GAME / 'region_boxes.h').as_posix()
STAGE = 'JSRF/Files/StageBin.cpp'
TAKE = 'void CStageRegions::setFirstMember(StageVisuals * visuals) {\n\tthis->visuals = visuals;\n'
ALL = 'for (UINT i = 0; i < this->visuals->count; i++) {\n'
NEAR = (f'jet2_regions::Near jet2_near(this->visuals, &position->x);{MARK} M79: only those whose box has the place\n'
        '{tabs}for (UINT i = jet2_near.from(0); i < this->visuals->count; i = jet2_near.from(i + 1)) {{\n')
FIND = 'int CStageRegions::FindRegion(D3DVECTOR * position, int hint) {\n'
SEARCH = '\tif (this->visuals != NULL) {\n'
FOUND = ('\t\t\t\tif (j < REGIONS(this->visuals)[i].subCount) {\n\t\t\t\t\treturn i;\n'
         '\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n\treturn -1;\n')
REMEMBERED = 'the same question again is answered from memory'


def host_edits():
    return []


def asked(tabs, first_test, why):
    return (STAGE, tabs + ALL + first_test, tabs + NEAR.format(tabs=tabs) + first_test, 1, why)


GAME_EDITS = [
    (STAGE, TAKE, f'#include "{HEADER}"{MARK} M79: a box for each region\n' + TAKE +
     f'\tjet2_regions::make<StageVisual, StageSubRegion>(visuals);{MARK}\n', 1, 'the boxes of a stage\'s regions'),
    asked('\t', '\t\tif (someVecsDirectionCheck(position, ((StageVisual *)this->visuals->regions.p)[i].bounds)) {\n',
          'the camera\'s region by the boxes'),
    asked('\t\t', '\t\t\tif (someVecsDirectionCheck(position, REGIONS(this->visuals)[i].bounds)) {\n',
          'a place\'s region by the boxes'),
    (STAGE, FIND + SEARCH,
     FIND + f'\treturn jet2_regions::answered(this->visuals, &position->x, hint, [&]() -> int {{{MARK}\n' + SEARCH,
     1, REMEMBERED),
    (STAGE, FOUND, FOUND + f'\t}});{MARK}\n', 1, REMEMBERED),
]
