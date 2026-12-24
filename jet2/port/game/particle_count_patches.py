"""M52 step 0 (profile/m52_count.h, particle_count.h): the calls of the count in the game's copy, config.PATCH_LISTS.
Nothing of what is drawn or computed changes; with JET2_M52_COUNT unset each call is one test of jet2_m52_on."""
import re
from pathlib import Path

GAME = Path(__file__).resolve().parent
COUNT = (GAME / 'particle_count.h').as_posix()
LISTED = (GAME.parent / 'profile' / 'm52_count.h').as_posix()
PARTICLES = 'JSRF/Effect/CParticleSystem.cpp'
PLAYER = 'JSRF/Player/CPlayer.cpp'
BOUNCING = 'JSRF/Actor/CBouncingStageObjects.cpp'
FALLING = 'JSRF/Stage/FallingStageObjectsExec.cpp'
MARK = '   // [jet2/port/game]'
WHY = "M52's count of the particle and list draws"


def host_edits():
    return []


def drawn_mesh(indent):
    """A particle's mesh->Draw, as DrawKind3 writes it, at `indent` tabs."""
    tab = '\t' * indent
    return (f'{tab}if (this->meshFrames == NULL) {{\n{tab}\tthis->mesh->Draw(NULL, 0.0f);\n'
            f'{tab}}} else {{\n{tab}\tthis->mesh->Draw(this->meshFrames, p->frame);\n{tab}}}\n'
            f'{tab}PopMatrix();\n')


def counted_mesh(indent):
    tab = '\t' * indent
    return (f'{tab}const Jet2M52Particle jet2_counted = '
            f'jet2_m52_particle_begins(*this->mesh, g_pMGameGLInterface);{MARK}\n'
            + drawn_mesh(indent).replace(f'{tab}PopMatrix();\n',
                                         f'{tab}jet2_m52_particle_ends(jet2_counted, g_lighting);{MARK}\n'
                                         f'{tab}PopMatrix();\n'))


GAME_EDITS = [
    # the game's own count of D3D draws, for the count to read
    ('MUSASHI/DeviceCaps.cpp', 'SGraphicsPerformanceCounters * g_perfCounters;\n',
     'SGraphicsPerformanceCounters * g_perfCounters;\n'
     f'extern "C" uint32_t jet2_m52_draws(void) {{ return g_perfCounters->drawCallCount; }}{MARK}\n', 1, WHY),
    # once a presented frame
    ('MUSASHI/GraphicsInitialize.cpp', 'void CMGameGL::calculatePerformance() {\n',
     f'extern "C" void jet2_m52_frame(void);{MARK}\n'
     'void CMGameGL::calculatePerformance() {\n'
     f'\tjet2_m52_frame();{MARK}\n', 1, WHY),

    # kind 3: the mesh's shape once a system, and each particle's draws
    (PARTICLES, 'void CParticleSystem::DrawKind3() {\n',
     '#include "CLensFlare.hpp"\n#include "../../MUSASHI/CBufferEntryList.hpp"\n'
     f'#include "{COUNT}"   // jet2/port/game: M52 count\nvoid CParticleSystem::DrawKind3() {{\n', 1, WHY),
    (PARTICLES, '\t\tthis->mesh->flags &= ~8;\n',
     '\t\tthis->mesh->flags &= ~8;\n'
     f'\t\tif (jet2_m52_on) {{{MARK}\n'
     '\t\t\tconst Jet2M52Shape jet2_shape = jet2_m52_shape(*this->mesh, this->meshFrames != NULL);\n'
     '\t\t\tjet2_m52_mesh_system(&jet2_shape);\n'
     '\t\t}\n', 1, WHY),
    (PARTICLES, drawn_mesh(3), counted_mesh(3), 1, WHY),
    (PARTICLES, drawn_mesh(6), counted_mesh(6), 1, WHY),
    # every kind: the system, its particles in view of the depth test and its draws
    (PARTICLES, '\tQuaternion((MGLQUATERNION *)&q);\n\tswitch (this->params.kind) {\n',
     '\tQuaternion((MGLQUATERNION *)&q);\n'
     f'\tconst unsigned jet2_draws = jet2_m52_on ? jet2_m52_draws() : 0;{MARK}\n'
     '\tswitch (this->params.kind) {\n', 1, WHY),
    (PARTICLES, '\t\tbreak;\n\t}\n\tPopMatrix();\n\tg_pMGameGLInterface->SetDepthWriteEnable(TRUE);\n',
     '\t\tbreak;\n\t}\n'
     f'\tif (jet2_m52_on) jet2_m52_system(this->params.kind, this->sortCount, '
     f'jet2_m52_draws() - jet2_draws);{MARK}\n'
     '\tPopMatrix();\n\tg_pMGameGLInterface->SetDepthWriteEnable(TRUE);\n', 1, WHY),

    # the three lists
    # (after the comment above the function, not at its first line: place_patches.py puts its own include there)
    (PLAYER, 'Case 5 tests the fade of model 0 but draws model 12, as in the original.\n',
     f'Case 5 tests the fade of model 0 but draws model 12, as in the original.\n'
     f'#include "{LISTED}"   // jet2/port/game: M52 count\n',
     1, WHY),
]
for path, list_name in ((BOUNCING, 'JET2_M52_BOUNCING'), (FALLING, 'JET2_M52_FALLING')):
    GAME_EDITS.append((path, 'this->objects[i].model->Draw(0, 0);',
                       f'JET2_M52_LISTED({list_name}, this->objects[i].model, this->objects[i].model->Draw(0, 0));',
                       2, WHY))


def count_pickup_draws(text):
    """(PickupList's model draws counted, the number of calls)."""
    return re.subn(r'(g_miscFile1Pointers\[\d+\])->Draw\((g_miscFile4Pointers\[\d+\], '
                   r'this->allocatedPickups\[i\]\.model[01]Frame)\);',
                   r'JET2_M52_LISTED(JET2_M52_PICKUPS, \1, \1->Draw(\2));', text)


def include_first(path_text):
    def rewrite(text):
        return f'#include "{path_text}"   // jet2/port/game: M52 count\n' + text, 1
    return rewrite


GAME_REWRITES = [
    (count_pickup_draws, {PLAYER: 7}, WHY),
    (include_first(LISTED), {BOUNCING: 1, FALLING: 1}, WHY),
]
