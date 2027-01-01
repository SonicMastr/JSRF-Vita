"""Writes the functions that load and free the effect files, and the one that frees an enemy, as the shadow tree has
them into a temporary folder under $HOME/.cache (they are the game's text, never written inside the repository), and
builds and runs test_effect_files.cpp with them."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='effect_files')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']


def main():
    if not PATCHES['ACTMAN'].is_file():
        print('SKIP: no Jet2 clone; the effect files are not run')
        return 0
    tables = shadow_text('JSRF/Effect/EffectTables.cpp')
    view = shadow_text('JSRF/Effect/EffectView.cpp')
    functions = [function_text(tables, 'BOOL FileManager::initEffect('),
                 function_text(view, 'BOOL FileManager::readEffect('),
                 function_text(view, 'void FileManager::freeEffect('),
                 function_text(shadow_text('JSRF/Files/EventFiles.cpp'), 'void FileManager::freeEnemy(')]
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-effects-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'effect_files.inc').write_bytes(('\n'.join(functions) + '\n').encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), '-I', str(TESTS.parents[1] / 'game'),
                        str(TESTS / 'test_effect_files.cpp'), '-o', str(out / 'effect_files')], check=True)
        return subprocess.run([str(out / 'effect_files')]).returncode


if __name__ == '__main__':
    sys.exit(main())
