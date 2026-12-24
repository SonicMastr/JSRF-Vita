"""Writes CCarGroup::FindTrackSegment as the shadow tree has it into a folder outside the repository ($HOME/.cache: it
is Jet2's text), and builds and runs test_track_segment.cpp with it."""
import hashlib
import runpy
import subprocess
import sys
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='track_segment')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']


def main():
    repo = TESTS.parents[3]
    out = Path.home() / '.cache' / 'jet2-game-walks' / hashlib.sha256(str(repo).encode()).hexdigest()[:16]
    out.mkdir(parents=True, exist_ok=True)
    text = shadow_text('JSRF/Actor/CCarGroup.cpp')
    assert 'jet2_track_segment(this, table, distance' in text and 'jet2_track_register(source' in text
    search = function_text(text, 'int CCarGroup::FindTrackSegment(')
    (out / 'search.inc').write_bytes(search.encode('latin-1'))
    subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(out),
                    str(TESTS / 'test_track_segment.cpp'), '-o', str(out / 'track_segment')], check=True)
    return subprocess.run([str(out / 'track_segment')]).returncode


if __name__ == '__main__':
    sys.exit(main())
