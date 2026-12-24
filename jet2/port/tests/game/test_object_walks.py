"""Writes the pickups' walks, without and with the edits of jet2/port/game/object_patches.py, and builds and runs
test_object_walks.cpp on them; and checks that every other walk's edit only adds lines that ask the cache. The texts are
Jet2's, so they are written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='object_walks')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
OBJECTS = runpy.run_path(str(TESTS.parents[1] / 'game' / 'object_patches.py'))
EDITS = OBJECTS['GAME_EDITS']

PICKUPS = 'JSRF/Player/CPlayer.cpp'
FUNCTIONS = ['void PickupList::Exec0Default()', 'void PickupList::Exec1Default()',
             'void PickupList::DrawListDefault(', 'int CActBase::GetFadeInView(']
# the files whose edits are run beside the game's text; the others' edits may only add asks (below)
RUN = {PICKUPS}
# what an edit that only asks may add to a walk: none of these lines changes anything the walk computes
ASKING = ('jet2_ask', 'if (jet2On) jet2_ask', 'if (jet2_m33_objects_on()) jet2_ask', 'const bool jet2On = jet2_m33_', '#include "', 'jet2_trail')


def cache():
    folder = Path.home() / '.cache'
    folder.mkdir(exist_ok=True)
    return folder


def without_edits(rel, text):
    for name, old, new, count, why in reversed(EDITS):
        if name == rel:
            found = text.count(new)
            assert found == count, f'{rel}: {found} of the {count} places of an edit'
            text = text.replace(new, old)
    return text


def only_adds_asks(rel, old, new):
    """The edit's new text is its old text with whole lines added, each an ask or what an ask needs."""
    kept = iter(old.splitlines())
    next_kept = next(kept, None)
    for line in new.splitlines():
        if line == next_kept:
            next_kept = next(kept, None)
        else:
            assert line.strip().startswith(ASKING) or line.strip() == '', f'{rel}: an edit adds more than asks: {line}'
    assert next_kept is None, f'{rel}: an edit loses a line: {next_kept}'


def main():
    for name, old, new, count, why in EDITS:
        shadow_text(name)   # every anchor is in its file, as often as said
        if name not in RUN:
            only_adds_asks(name, old, new)
    text = shadow_text(PICKUPS)
    plain = without_edits(PICKUPS, text)
    original = [function_text(plain, signature) for signature in FUNCTIONS]
    patched = [function_text(text, signature) for signature in FUNCTIONS]
    assert original != patched
    with tempfile.TemporaryDirectory(prefix='jet2-object-walks-', dir=cache()) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes('\n\n'.join(original).encode('latin-1'))
        (out / 'patched.inc').write_bytes('\n\n'.join(patched).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O1', '-g', '-w', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I', str(out), str(TESTS / 'test_object_walks.cpp'), '-o',
                        str(out / 'object_walks')], check=True)
        return subprocess.run([str(out / 'object_walks')]).returncode


if __name__ == '__main__':
    sys.exit(main())
