"""Writes CCarGroup::FindTrackSegment as the shadow tree has it into a temporary folder under $HOME/.cache (it is Jet2's
text, never written inside the repository), and builds and runs test_track_segment.cpp with it."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='track_segment')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']


def main():
    text = shadow_text('JSRF/Actor/CCarGroup.cpp')
    assert 'jet2_track_segment(this, table, distance' in text and 'jet2_track_register(source' in text
    search = function_text(text, 'int CCarGroup::FindTrackSegment(')
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-track-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'search.inc').write_bytes(search.encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(out),
                        str(TESTS / 'test_track_segment.cpp'), '-o', str(out / 'track_segment')], check=True)
        return subprocess.run([str(out / 'track_segment')]).returncode


if __name__ == '__main__':
    sys.exit(main())
