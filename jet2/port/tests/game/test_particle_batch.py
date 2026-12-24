"""Writes DrawKind3 with the edits of jet2/port/game/particle_count_patches.py and particle_batch_patches.py (from the
user's clone, in memory), and checks that each of its two mesh draws is the game's own unless the batch takes the
particle, after the count's hooks. The C++ of the batch is test_particle_batch.cpp's."""
import runpy
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='particle_batch')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
BATCH = runpy.run_path(str(TESTS.parents[1] / 'game' / 'particle_batch_patches.py'))


def main():
    body = function_text(shadow_text(BATCH['PARTICLES']), 'void CParticleSystem::DrawKind3(')
    assert body.count('Jet2ParticleSystem jet2_batch(this->mesh, this->meshFrames != NULL, jet2_m52_on != 0);') == 1
    assert body.index('this->mesh->flags &= ~8;') < body.index('jet2_batch(') < body.index('for (s = 0;')
    for indent in (3, 6):
        assert body.count(BATCH['batched'](indent)) == 1, indent
    assert body.count('this->mesh->Draw(NULL, 0.0f);') == 2
    print('particle batch patches: ok')


if __name__ == '__main__':
    main()
