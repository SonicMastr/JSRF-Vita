"""M52 step 1 (particle_batch.h, particle_batch_game.h): a particle system of kind 3 in one draw, in the game's copy,
config.PATCH_LISTS after particle_count_patches.py. With JET2_M52_BATCH off, or for a system the batch does not take,
DrawKind3 draws as before."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
GLUE = (GAME / 'particle_batch_game.h').as_posix()
PARTICLES = 'JSRF/Effect/CParticleSystem.cpp'
MARK = '   // [jet2/port/game]'
WHY = "M52: a particle system's particles in one draw"


def host_edits():
    return []


def drawn(indent):
    """A particle's mesh->Draw, as DrawKind3 writes it, at `indent` tabs."""
    tab = '\t' * indent
    return (f'{tab}if (this->meshFrames == NULL) {{\n{tab}\tthis->mesh->Draw(NULL, 0.0f);\n'
            f'{tab}}} else {{\n{tab}\tthis->mesh->Draw(this->meshFrames, p->frame);\n{tab}}}\n')


def batched(indent):
    tab = '\t' * indent
    inner = ''.join('\t' + line + '\n' for line in drawn(indent).splitlines())
    return f'{tab}if (!jet2_batch.add()) {{{MARK}\n{inner}{tab}}}\n'


GAME_EDITS = [
    (PARTICLES, 'void CParticleSystem::DrawKind3() {\n',
     '#include "CLensFlare.hpp"\n'
     f'#include "{GLUE}"   // jet2/port/game: M52 batch\nvoid CParticleSystem::DrawKind3() {{\n', 1, WHY),
    (PARTICLES, '\t\tint n = 0;\n\t\tint s;\n',
     f'\t\tJet2ParticleSystem jet2_batch(this->mesh, this->meshFrames != NULL, jet2_m52_on != 0);{MARK}\n'
     '\t\tint n = 0;\n\t\tint s;\n', 1, WHY),
    (PARTICLES, drawn(3), batched(3), 1, WHY),
    (PARTICLES, drawn(6), batched(6), 1, WHY),
]
