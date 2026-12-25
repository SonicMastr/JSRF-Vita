"""Writes FileManager::BeginReadFromPath and StartBuildCacheIfNeeded as the shadow tree has them into a temporary folder
under $HOME/.cache (they are the game's text, never written inside the repository), and builds and runs
test_file_reads.cpp with them."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='file_reads')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']


def main():
    if not PATCHES['ACTMAN'].is_file():
        print('SKIP: no Jet2 clone; the file reads are not run')
        return 0
    begin = function_text(shadow_text('JSRF/Files/FileTypeReaders.cpp'), 'BOOL FileManager::BeginReadFromPath(')
    build = function_text(shadow_text('JSRF/Files/CCacheBuilder.cpp'), 'void StartBuildCacheIfNeeded(')
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-files-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'file_reads.inc').write_bytes((begin + '\n' + build + '\n').encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), str(TESTS / 'test_file_reads.cpp'), '-o',
                        str(out / 'file_reads')], check=True)
        return subprocess.run([str(out / 'file_reads')]).returncode


if __name__ == '__main__':
    sys.exit(main())
