"""Changes of the game's code for its skeletons (spec m31i). Read by build/edits.py as a patch list
(config.PATCH_LISTS), after game_patches.py.

The results are the game's: the walk of a skeleton at its keys makes each bone's matrix with one call of the matrix
library (bone_walk.h), and the loops over a skeleton's bones send the same constants in one call (bone_palette.h).
"""
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
PALETTE_INCLUDE = f'#include "{(HERE / "bone_palette.h").as_posix()}"   // jet2/port/game: a skeleton\'s constants at once\n'

# A skeleton's constants, bone by bone, in the two forms the game has (bone_palette.h). The second is the cloth grid's,
# which pushes and pops the matrix around each bone.
PALETTE_LOOP = re.compile(r'^([ \t]*)for \(UINT (\w+) = 0; \2 < this->matrixCount; \2\+\+\) \{\n'
                          r'[ \t]*LoadMatrix\(((?:this->|other->)?matrices)\[\2\]\.m\);\n'
                          r'[ \t]*(?:context|vertex)->SetShaderConstant\(\2 \* 4 \+ 11, NULL, 2\);\n'
                          r'[ \t]*\}\n', re.MULTILINE)
CLOTH_LOOP = re.compile(r'^([ \t]*)for \(UINT (\w+) = 0; \2 < this->model->matrixCount; \2\+\+\) \{\n'
                        r'[ \t]*PushMatrix\(\);\n'
                        r'[ \t]*LoadMatrix\(this->model->matrices\[\2\]\.m\);\n'
                        r'[ \t]*context->SetShaderConstant\(\2 \* 4 \+ 11, NULL, 2\);\n'
                        r'[ \t]*PopMatrix\(\);\n'
                        r'[ \t]*\}\n', re.MULTILINE)

# The game's files with such a loop, and how many each has (test_bone_palette.py checks that there are no others).
PALETTE_SITES = {
    'JSRF/Effect/ClothGrid_MAYBE.cpp': 1,
    'JSRF/Effect/SkinShaders.cpp': 1,
    'JSRF/Mission/CGizaProgress_MAYBE.cpp': 1,
    'JSRF/Mission/CWeightedProgress_MAYBE.cpp': 4,
    'JSRF/Mission/Progress.cpp': 4,
}


def _whole(match):
    return f'{match[1]}jet2_bone_constants({match[3]}, this->matrixCount);\n'


def _cloth(match):
    indent = match[1]
    return (f'{indent}if (this->model->matrixCount != 0) {{\n'
            f'{indent}\tPushMatrix();\n'
            f'{indent}\tjet2_bone_constants(this->model->matrices, this->model->matrixCount);\n'
            f'{indent}\tPopMatrix();\n'
            f'{indent}}}\n')


def one_call_a_skeleton(text):
    """(text, count): every loop over a skeleton's bones replaced, and bone_palette.h included after the last #include
    before the first of them."""
    first = min((match.start() for loop in (PALETTE_LOOP, CLOTH_LOOP) for match in loop.finditer(text)), default=None)
    if first is None:
        return text, 0
    includes = list(re.finditer(r'^#include[^\n]*\n', text[:first], re.MULTILINE))
    at = includes[-1].end() if includes else 0
    text, whole = PALETTE_LOOP.subn(_whole, text)
    text, cloth = CLOTH_LOOP.subn(_cloth, text)
    return text[:at] + PALETTE_INCLUDE + text[at:], whole + cloth


def host_edits():
    return []


# The game's walk stays, unused, under another name; bone_walk.h defines DrawMeshTreeAtKeys in its place, where
# BlendAngles and the unit's types are known.
WALK_SIGNATURE = 'void DrawMeshTreeAtKeys(Progress * drawer, ProgressMesh * mesh, AnimCursor * cursor) {\n'

GAME_EDITS = [
    ('JSRF/Core/KeyframeAnimation.cpp', WALK_SIGNATURE,
     f'#include "{(HERE / "bone_walk.h").as_posix()}"   // jet2/port/game: a skeleton at its keys, one call a bone\n'
     'static void jet2_game_DrawMeshTreeAtKeys(Progress * drawer, ProgressMesh * mesh, AnimCursor * cursor) {\n',
     1, "the walk makes each bone's matrix with one call"),
]


GAME_REWRITES = [(one_call_a_skeleton, PALETTE_SITES, "a skeleton's constants are sent in one call")]
