"""Writes CTrackCar::ContactSide and LaneSide, without and with jet2/port/game/cars_patches.py's CONTACT_EDITS, and the
track functions of CCarGroup they reach, into a temporary folder under $HOME/.cache (the texts are Jet2's, never written
inside the repository), and builds and runs test_car_contact.cpp on them."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='car_contact')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
CARS_PATCHES = runpy.run_path(str(TESTS.parents[1] / 'game' / 'cars_patches.py'), run_name='car_contact')
CAR = 'JSRF/Actor/CTrackCar.cpp'
GROUP = 'JSRF/Actor/CCarGroup.cpp'


def without(edits, rel, text):
    for name, old, new, count, why in reversed(edits):
        if name == rel:
            found = text.count(new)
            assert found == count, f'{rel}: {found} of the {count} places of an edit'
            text = text.replace(new, old)
    return text


def world(car_text, group_text):
    parts = [function_text(group_text, signature) for signature in (
        'int CCarGroup::FindTrackSegment(', 'void CCarGroup::PointOnTrack(int lane',
        'void CCarGroup::PointOnTrackAt_MAYBE(')]
    side = function_text(car_text, 'int CTrackCar::LaneSide()')
    side = side.replace('{\n', '{\n\tg_sides++;\n', 1)   # how often it is called
    parts += [side, function_text(car_text, 'UINT CTrackCar::ContactSide(ColliderResult ** results)')]
    return '\n\n'.join(parts)


def main():
    car = shadow_text(CAR)
    group = shadow_text(GROUP)
    plain = without(CARS_PATCHES['CONTACT_EDITS'], CAR, car)
    assert plain != car
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-contact-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes(world(plain, group).encode('latin-1'))
        (out / 'patched.inc').write_bytes(world(car, group).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), '-I', str(TESTS),
                        str(TESTS / 'test_car_contact.cpp'), '-o', str(out / 'car_contact')], check=True)
        return subprocess.run([str(out / 'car_contact')]).returncode


if __name__ == '__main__':
    sys.exit(main())
