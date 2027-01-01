"""The boxes kept for a stage's regions (game/region_boxes.h, M79): test_region_boxes.cpp, with the game's questions
about regions as they are and as game/region_patches.py leaves them, under AddressSanitizer and UBSan, on random regions
and on those of every stage of the disc that JSRF_DISC names (without it, on the random ones only).

The texts are Jet2's, so they are written into a temporary folder under $HOME/.cache, never inside the repository, and
deleted."""
import os
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='region_boxes')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
EDITS = runpy.run_path(str(PORT / 'game' / 'region_patches.py'))
STAGE = EDITS['STAGE']
FUNCTIONS = ['void CStageRegions::setFirstMember(StageVisuals * visuals) {',
             'void CStageRegions::UpdateVisibleRegions(D3DVECTOR * position) {',
             'int CStageRegions::FindRegion(D3DVECTOR * position, int hint) {']


def without_edits(text):
    for name, old, new, count, why in reversed(EDITS['GAME_EDITS']):
        assert name == STAGE and text.count(new) == count, why
        text = text.replace(new, old)
    return text


def disc_stages():
    disc = os.environ.get('JSRF_DISC')
    return sorted(str(file) for file in (Path(disc) / 'Media' / 'Stage').glob('*_.bin')) if disc else []


def main():
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-region-boxes-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        patched = shadow_text(STAGE)
        for label, text in {'original': without_edits(patched), 'patched': patched}.items():
            functions = '\n\n'.join(function_text(text, signature) for signature in FUNCTIONS)
            (out / f'{label}.inc').write_bytes(functions.encode('latin-1'))
        program = str(out / 'region_boxes')
        subprocess.run(['g++', '-std=c++17', '-O2', '-g', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        str(TESTS / 'test_region_boxes.cpp'), '-I', str(TESTS / 'neon_shim'), '-I', str(out),
                        '-I', str(PORT / 'game'), '-o', program], check=True)
        return subprocess.run([program, *disc_stages()]).returncode


if __name__ == '__main__':
    sys.exit(main())
