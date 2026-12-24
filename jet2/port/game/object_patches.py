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

# --- CParticleSystem: particles of 0x88 bytes, each a heap block of its own, behind an array of slots ---
# Every walk over them waits for each particle's first line. The asks only read the slot array and the order, both
# within their lengths.
PARTICLES = 'JSRF/Effect/CParticleSystem.cpp'
WHOLE = '0, 32, 64, 96, 128, 135'   # every line of a particle wherever it starts
PARTICLE_ON = f'\tconst bool jet2On = jet2_m33_particles_on() != 0;{MARK}\n'
ORDERED = ('\t\t\tint index = this->sortOrder[s];\n'
           '\t\t\tParticle * p = this->particles[index];\n')

GAME_EDITS += [
    (PARTICLES, 'void CParticleSystem::AgeParticles() {\n',
     f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\nvoid CParticleSystem::AgeParticles() {{\n'
     + PARTICLE_ON, 1, ASKS),
    (PARTICLES,
     '\t\tfor (int i = 0; i < (int)this->params.count; i++) {\n'
     '\t\t\tParticle * particle = this->particles[i];\n\t\t\tif (particle) {\n\t\t\t\tparticle->age++;\n',
     '\t\tfor (int i = 0; i < (int)this->params.count; i++) {\n'
     f'\t\t\tif (jet2On) jet2_ask_slot<44, 52>(this->particles, i + 4, (int)this->params.count);{MARK}\n'
     '\t\t\tParticle * particle = this->particles[i];\n\t\t\tif (particle) {\n\t\t\t\tparticle->age++;\n', 1, ASKS),
    # CollectVisible reads each particle's position alone
    (PARTICLES,
     '\tthis->sortCount = 0;\n\tfor (int i = 0; i < (int)this->params.count; i++) {\n',
     '\tthis->sortCount = 0;\n'
     + PARTICLE_ON +
     '\tfor (int i = 0; i < (int)this->params.count; i++) {\n'
     f'\t\tif (jet2On) jet2_ask_slot<0, 8>(this->particles, i + 6, (int)this->params.count);{MARK}\n', 1, ASKS),
    # the step
    (PARTICLES,
     '\tfor (int i = 0; i < this->params.count; i++) {\n\t\tParticle * p = this->particles[i];\n'
     '\t\tif (p == NULL) {\n',
     PARTICLE_ON +
     '\tfor (int i = 0; i < this->params.count; i++) {\n'
     f'\t\tif (jet2On) jet2_ask_slot<{WHOLE}>(this->particles, i + 3, this->params.count);{MARK}\n'
     '\t\tParticle * p = this->particles[i];\n\t\tif (p == NULL) {\n', 1, ASKS),
    # the four draws, along the sorted order
    (PARTICLES, ORDERED,
     f'\t\t\tif (jet2On) jet2_ask_sorted<{WHOLE}>(this->particles, this->sortOrder, s + 2, this->sortCount);'
     f'{MARK}\n' + ORDERED, 4, ASKS),
]
GAME_EDITS += [(PARTICLES, f'void CParticleSystem::DrawKind{kind}() {{\n',
                f'void CParticleSystem::DrawKind{kind}() {{\n' + PARTICLE_ON, 1, ASKS) for kind in range(4)]

# --- the stage objects and the rails: arrays walked a tick and a camera at a time ---
# The offsets are what each walk reads first of an element (the structures' own comments, and the ELF).
STAGE_SET = 'JSRF/Stage/CStageObjectSet.cpp'
FALLING = 'JSRF/Stage/FallingStageObjectsExec.cpp'
BOUNCING = 'JSRF/Actor/CBouncingStageObjects.cpp'
COLLISIONS = 'JSRF/Stage/CSysColiManager.cpp'
OBJECTS_ON = f'\tconst bool jet2On = jet2_m33_objects_on() != 0;{MARK}\n'
INCLUDE = f'#include "{WALKS}"   // jet2/port/game: the walks ask ahead\n'


def ask_elements(array, lines, ahead):
    return f'if (jet2On) jet2_ask_element<{lines}>({array}, i + {ahead}, this->count);{MARK}\n'


# StageItem, 0x248 bytes: active 0, the matrices' inputs from 0x2C, regionHandle 0xB4, translation and rotation 0xC0,
# model 0xF0, motion 0x144, the collision file 0x238
GAME_EDITS += [
    (STAGE_SET, 'void CStageObjectSet::Exec0Default() {\n',
     INCLUDE + 'void CStageObjectSet::Exec0Default() {\n' + OBJECTS_ON, 1, ASKS),
    (STAGE_SET, '\tfor (UINT i = 0; i < this->count; i++) {\n\t\tif (this->items[i].active != 0) {\n',
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     '\t\t' + ask_elements('this->items', '0, 64, 180, 204, 324, 568', 2) +
     '\t\tif (this->items[i].active != 0) {\n', 1, ASKS),
    (STAGE_SET, 'void CStageObjectSet::DrawListDefault(unsigned phase) {\n',
     'void CStageObjectSet::DrawListDefault(unsigned phase) {\n' + OBJECTS_ON, 1, ASKS),
    (STAGE_SET, '\tfor (UINT i = 0; i < this->count; i++) {\n\t\tif (this->items[i].active != 0 && ',
     '\tfor (UINT i = 0; i < this->count; i++) {\n'
     '\t\t' + ask_elements('this->items', '0, 44, 180, 204, 240, 324', 3) +
     '\t\tif (this->items[i].active != 0 && ', 1, ASKS),
    # FallingObject, 0x1CC bytes (game_patches.py asks for regionHandle, 136): state 8, the placement's angles 0x2C,
    # model 0x90 and position, matrix 0xE4, visibility 0x124
    (FALLING, 'void CFallingStageObjects::DrawListDefault(unsigned phase) {\n',
     INCLUDE + 'void CFallingStageObjects::DrawListDefault(unsigned phase) {\n' + OBJECTS_ON, 1, ASKS),
    (FALLING, '\t\tjet2_ask<136>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n',
     '\t\tjet2_ask<136>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n'
     '\t\t' + ask_elements('this->objects', '8, 44, 152, 228, 292', 4), 1, ASKS),
    # BouncingStageObject, 0x1D0 bytes (game_patches.py asks for 0 and 12): the placement's angles 0x2C, data.flags
    # 100, model 0x88, position 0x98 and angles, visibility 0x138
    (BOUNCING, 'void CBouncingStageObjects::DrawListDefault(unsigned phase) {\n',
     INCLUDE + 'void CBouncingStageObjects::DrawListDefault(unsigned phase) {\n' + OBJECTS_ON, 1, ASKS),
    (BOUNCING, '\t\tjet2_ask<0, 12>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n',
     '\t\tjet2_ask<0, 12>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n'
     '\t\t' + ask_elements('this->objects', '44, 100, 152, 180, 312', 4), 1, ASKS),
    # FindRails tests one piece of a rail after the other: the nodes, 24 bytes each
    (COLLISIONS, 'static __forceinline BOOL stagePieceHit(', INCLUDE + 'static __forceinline BOOL stagePieceHit(', 1, ASKS),
    (COLLISIONS, '\tself->SegmentBounds(&pieceBounds, &path->nodes[k - 1].pos, &path->nodes[k].pos);\n',
     f'\tif (jet2_m33_objects_on()) jet2_ask_element<0>(path->nodes, k + 6, path->nodeCnt);{MARK}\n'
     '\tself->SegmentBounds(&pieceBounds, &path->nodes[k - 1].pos, &path->nodes[k].pos);\n', 1, ASKS),
]

