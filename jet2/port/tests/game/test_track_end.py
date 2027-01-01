"""Writes CCarGroup::PointOnTrack and the search it calls, without and with jet2/port/game/cars_patches.py's END_EDITS,
into a temporary folder under $HOME/.cache (the text is Jet2's, never written inside the repository), and builds and
runs test_track_end.cpp on them."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
CONTACT = runpy.run_path(str(TESTS / 'test_car_contact.py'), run_name='track_end')
GROUP = CONTACT['GROUP']


def world(text):
    return '\n\n'.join(CONTACT['function_text'](text, signature) for signature in (
        'int CCarGroup::FindTrackSegment(', 'void CCarGroup::PointOnTrack(int lane'))


def main():
    patched = CONTACT['shadow_text'](GROUP)
    plain = CONTACT['without'](CONTACT['CARS_PATCHES']['END_EDITS'], GROUP, patched)
    assert plain != patched
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-track-end-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes(world(plain).encode('latin-1'))
        (out / 'patched.inc').write_bytes(world(patched).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), '-I', str(TESTS),
                        str(TESTS / 'test_track_end.cpp'), '-o', str(out / 'track_end')], check=True)
        return subprocess.run([str(out / 'track_end')]).returncode


if __name__ == '__main__':
    sys.exit(main())
