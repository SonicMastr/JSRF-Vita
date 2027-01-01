"""The game thread's particles and pickups made cheaper (object_walks.h): config.PATCH_LISTS. Each edit
keeps what the walk does; tests/game/test_object_walks.py runs the pickups' walks beside the game's."""
from pathlib import Path

GAME = Path(__file__).resolve().parent
WALKS = (GAME / 'object_walks.h').as_posix()
PLAYER = 'JSRF/Player/CPlayer.cpp'
MARK = '   // [jet2/port/game]'
ASKS = 'the walk asks for the lines it reads ahead of time'
UNSEEN = 'a pickup that phase 1 does not draw needs no matrix'


def host_edits():
    return []


# --- PickupList: an array of 84-byte pickups, walked by both Exec steps and both draw phases ---
# A pickup is read from 0 (position) to 60 (query.results) and written a little further; 8 places ahead is 21 lines.
PICKUP_ASK = 'jet2_ask_element<0, 32, 64, 83>(this->allocatedPickups, i + 8, this->count);'
SHOWN_LOOP = ('\t\t\tfor (i = 0; i < this->count; i++) {\n',
              '\t\t\t\tif (this->allocatedPickups[i].visible == FALSE ||\n'
              '\t\t\t\t    !g_stageRegions.IsRegionMarked(this->allocatedPickups[i].regionHandle)) {\n'
              '\t\t\t\t\tcontinue;\n\t\t\t\t}\n')
PLACED = ('\t\t\t\tPushMatrix();\n'
          '\t\t\t\tSetTranslateTransformedCoord(&this->allocatedPickups[i].position.x);\n'
          '\t\t\t\tScale(this->allocatedPickups[i].scale, this->allocatedPickups[i].scale, '
          'this->allocatedPickups[i].scale);\n')
# the vs. item of phase 0's case 5 is about to be drawn and marked as drawn
VS_DRAW = '\t\t\t\t\t\t\tg_miscFile1Pointers[12]->stage1AlphaOffset = this->allocatedPickups[i].light;\n'
PHASE_1 = '\t\tcase 1:\n\t\t\tg_pMGameGLInterface->SetNormalizeNormals(TRUE);\n'
DRAW_LIST = 'void PickupList::DrawListDefault(unsigned phase) {\n\tUINT i;\n'

GAME_EDITS = [
    (PLAYER, 'void PickupList::Exec0Default() {\n',
     f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\nvoid PickupList::Exec0Default() {{\n', 1, ASKS),
    (PLAYER,
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     '\t\tif (this->allocatedPickups[i].visible && this->allocatedPickups[i].drawn) {\n',
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     f'\t\t{PICKUP_ASK}{MARK}\n'
     '\t\tif (this->allocatedPickups[i].visible && this->allocatedPickups[i].drawn) {\n', 1, ASKS),
    (PLAYER, 'void PickupList::Exec1Default() {\n\tfor (UINT i = 0; i < this->count; i++) {\n',
     'void PickupList::Exec1Default() {\n'
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     f'\t\t{PICKUP_ASK}{MARK}\n', 1, ASKS),
    (PLAYER, ''.join(SHOWN_LOOP), f'{SHOWN_LOOP[0]}\t\t\t\t{PICKUP_ASK}{MARK}\n{SHOWN_LOOP[1]}', 2, ASKS),
    # phase 1: only a drawn vs. item does anything between the push and the pop
    (PLAYER, PLACED + '\t\t\t\tif (this->allocatedPickups[i].type == 5 && this->allocatedPickups[i].drawn) {\n',
     '\t\t\t\tif (!(this->allocatedPickups[i].type == 5 && this->allocatedPickups[i].drawn)) continue;'
     f'{MARK}\n'
     + PLACED + '\t\t\t\tif (this->allocatedPickups[i].type == 5 && this->allocatedPickups[i].drawn) {\n', 1, UNSEEN),
    # ... and only phase 0 marks one as drawn: before it has done so once, phase 1 has nothing to look for
    (PLAYER, DRAW_LIST, f'{DRAW_LIST}\tstatic bool jet2_vs_drawn;{MARK}\n', 1, UNSEEN),
    (PLAYER, VS_DRAW, f'{VS_DRAW}\t\t\t\t\t\t\tjet2_vs_drawn = true;{MARK}\n', 1, UNSEEN),
    (PLAYER, PHASE_1 + SHOWN_LOOP[0],
     f'{PHASE_1}\t\t\tfor (i = 0; jet2_vs_drawn && i < this->count; i++) {{{MARK}\n', 1, UNSEEN),
]

# --- CParticleSystem: particles of 0x88 bytes, each a heap block of its own, behind an array of slots ---
# Every walk over them waits for each particle's first line. The asks only read the slot array and the order, both
# within their lengths.
PARTICLES = 'JSRF/Effect/CParticleSystem.cpp'
WHOLE = '0, 32, 64, 96, 128, 135'   # every line of a particle wherever it starts
ORDERED = ('\t\t\tint index = this->sortOrder[s];\n'
           '\t\t\tParticle * p = this->particles[index];\n')

GAME_EDITS += [
    (PARTICLES, 'void CParticleSystem::AgeParticles() {\n',
     f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\nvoid CParticleSystem::AgeParticles() {{\n', 1, ASKS),
    (PARTICLES,
     '\t\tfor (int i = 0; i < (int)this->params.count; i++) {\n'
     '\t\t\tParticle * particle = this->particles[i];\n\t\t\tif (particle) {\n\t\t\t\tparticle->age++;\n',
     '\t\tfor (int i = 0; i < (int)this->params.count; i++) {\n'
     f'\t\t\tjet2_ask_slot<44, 52>(this->particles, i + 4, (int)this->params.count);{MARK}\n'
     '\t\t\tParticle * particle = this->particles[i];\n\t\t\tif (particle) {\n\t\t\t\tparticle->age++;\n', 1, ASKS),
    # CollectVisible reads each particle's position alone
    (PARTICLES,
     '\tthis->sortCount = 0;\n\tfor (int i = 0; i < (int)this->params.count; i++) {\n',
     '\tthis->sortCount = 0;\n'
     '\tfor (int i = 0; i < (int)this->params.count; i++) {\n'
     f'\t\tjet2_ask_slot<0, 8>(this->particles, i + 6, (int)this->params.count);{MARK}\n', 1, ASKS),
    # the step
    (PARTICLES,
     '\tfor (int i = 0; i < this->params.count; i++) {\n\t\tParticle * p = this->particles[i];\n'
     '\t\tif (p == NULL) {\n',
     '\tfor (int i = 0; i < this->params.count; i++) {\n'
     f'\t\tjet2_ask_slot<{WHOLE}>(this->particles, i + 3, this->params.count);{MARK}\n'
     '\t\tParticle * p = this->particles[i];\n\t\tif (p == NULL) {\n', 1, ASKS),
    # the four draws, along the sorted order
    (PARTICLES, ORDERED,
     f'\t\t\tjet2_ask_sorted<{WHOLE}>(this->particles, this->sortOrder, s + 2, this->sortCount);'
     f'{MARK}\n' + ORDERED, 4, ASKS),
]

# --- CSoundManager: every sound the game has loaded, asked each tick whether it is to start, stop or go on ---
# Nearly all are silent, and each answer reads six places of an object of 1.2 KB that is in neither cache (the offsets
# in the ELF, CSoundBuffer::UpdatePlayback in the m78a-corner capture: 0.19 ms a tick).
SOUNDS = 'MUSASHI/SoundManager.cpp'
SOUND_LOOP = '\t\t\tSoundObject * item = (SoundObject *)*it;\n'
SOUND_STEP = '\t\t\tif (item != NULL) {\n\t\t\t\thr = item->UpdatePlayback();\n'

GAME_EDITS += [
    (SOUNDS, 'HRESULT __stdcall CSoundManager::UpdatePlayback() {\n',
     f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\n'
     'HRESULT __stdcall CSoundManager::UpdatePlayback() {\n', 1, ASKS),
    (SOUNDS, SOUND_LOOP + SOUND_STEP,
     f'{SOUND_LOOP}\t\t\tjet2_ask_slot<0, 16, 56, 588, 644, 1232>(&*it, 2, (int)(this->sounds.end() - it));{MARK}\n'
     f'{SOUND_STEP}', 1, ASKS),
]

# --- CStageObjectSet: placed objects of 584 bytes, most without a motion: a step or a draw finds nothing to do ---
# A step reads active 0, state 12, kind 16, regionHandle 180, translation 192 (outside every region) and motion 324; a
# draw active and regionHandle.
SET = 'JSRF/Stage/CStageObjectSet.cpp'
SET_LOOP = '\tfor (UINT i = 0; i < this->count; i++) {\n'


def set_walk(function, lines, before=''):
    return (SET, function + SET_LOOP, before + function + SET_LOOP
            + f'\t\tjet2_ask_element<{lines}>(this->items, i + 3, this->count);{MARK}\n', 1, ASKS)


GAME_EDITS += [
    set_walk('void CStageObjectSet::Exec0Default() {\n\tTICK_EVERY(this);\n', '0, 16, 180, 203, 324',
             f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\n'),
    set_walk('void CStageObjectSet::DrawListDefault(unsigned phase) {\n', '0, 180'),
]
