"""The walks over stage objects and pickups with their matrices and sphere tests in registers (jet2/port/game
place_walks.h, place_patches.py), beside the game's statements: writes what the patched game has at every such place
into .inc files, and builds and runs test_place.cpp on them and jet2/port/engine/MatrixStack.cpp with NEON paths over
the shim. The texts are Jet2's, so they are written into a temporary folder under $HOME/.cache, never inside the
repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='place')
shadow_text, function_text, JET2 = PATCHES['shadow_text'], PATCHES['function_text'], PATCHES['JET2']
PLACE = runpy.run_path(str(PORT / 'game' / 'place_patches.py'))
EDITS = PLACE['GAME_EDITS']

# the functions whose places are compiled, and how many there are in each
WALKS = [(PLACE['STAGE_SET'], 'void CStageObjectSet::DrawListDefault(', 7),
         (PLACE['BOUNCING'], 'void CBouncingStageObjects::DrawListDefault(', 2),
         (PLACE['FALLING'], 'void CFallingStageObjects::DrawListDefault(', 2),
         (PLACE['MOTION'], 'void CMotionStageObjects::DrawListDefault(', 1),
         (PLACE['PLAYER'], 'void PickupList::DrawListDefault(', 2)]


def without_edits(rel, text):
    """<rel> as the build would have it without place_patches.py."""
    for name, old, new, count, why in reversed(EDITS):
        if name == rel:
            assert text.count(new) == count, f'{rel}: {text.count(new)} of {count}: {why}'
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
            assert line.strip().startswith(('#include "', 'const bool jet2Asks = jet2_m50_ask_on()',
                                            'if (jet2Asks) jet2_ask<')), f'{rel}: an edit adds more than asks: {line}'
    assert next_kept is None, f'{rel}: an edit loses a line: {next_kept}'


def blocks(function, switch):
    """Each `if (switch()) {...} else {...}` of a function, whole, with the game's statements dedented once."""
    found = []
    at = 0
    while True:
        at = function.find(f'if ({switch}()) {{', at)
        if at < 0:
            return found
        start = function.rfind('\n', 0, at) + 1
        indent = function[start:at]
        other = function.index(f'\n{indent}}} else {{\n', at)
        end = function.index(f'\n{indent}}}\n', other + 1) + len(indent) + 3
        game = function[function.index('\n', other + 1) + 1:function.rfind('\n', 0, end - 1) + 1]
        found.append((function[start:end], ''.join(line[1:] + '\n' for line in game.splitlines())))
        at = end


def main():
    if not (JET2 / 'src' / 'JSRF').is_dir():
        print('test_place: skipped, no Jet2 clone')
        return 0
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    for rel, old, new, count, why in PLACE['ASK_EDITS']:
        assert shadow_text(rel).count(new.split('\n')[-2]) >= 1, f'{rel}: the ask is there'
        only_adds_asks(rel, old, new)
    with tempfile.TemporaryDirectory(prefix='jet2-game-place-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        written = []
        for rel, signature, places in WALKS:
            text = shadow_text(rel)
            original = function_text(without_edits(rel, text), signature)
            here = blocks(function_text(text, signature), 'jet2_m50_place_on')
            assert len(here) == places, f'{rel}: {len(here)} places'
            for whole, game in here:
                assert game in original, f'{rel}: the other branch is the game\'s own statements'
                written.append(whole)
        with open(out / 'places.inc', 'wb') as places_inc:
            for n, whole in enumerate(written):
                places_inc.write(f'void place{n}() {{\n{whole}}}\n'.encode('latin-1'))
        names = ', '.join(f'&Walk::place{n}' for n in range(len(written)))
        (out / 'table.inc').write_bytes(f'void (Walk::*const kPlaces[])() = {{{names}}};\n'.encode('latin-1'))
        for name, rel, signature in [('model.inc', PLACE['HELPERS'], 'int TestModelVisible('),
                                     ('mesh.inc', PLACE['MESH_DRAW'], 'BOOL IsMeshVisible(')]:
            (out / name).write_bytes(function_text(shadow_text(rel), signature).encode('latin-1'))
        player = shadow_text(PLACE['PLAYER'])
        (out / 'fade.inc').write_bytes(function_text(player, 'int CActBase::GetFadeInView(').encode('latin-1'))
        draw = function_text(player, 'void PickupList::DrawListDefault(')
        start = draw.index('if (jet2_m50_cull_on()) {')
        start = draw.rfind('\n', 0, start) + 1
        end = draw.index('if (jet2_m50_place_on()', start)
        (out / 'passed.inc').write_bytes(draw[start:draw.rfind('\n', 0, end) + 1].encode('latin-1'))
        # the pickup's matrix, as the game's statements have it
        (out / 'pickup.inc').write_bytes(''.join(s + '\n' for s in PLACE['PICKUP_CHAIN']).encode('latin-1'))

        # -U__x86_64__: the NEON paths, over the shim; -fpermissive: uintptr_t is then 32 bits (in a function not run)
        flags = ['-std=c++17', '-O2', '-ffp-contract=off', '-DJET2_ENGINE_TEST', '-D__fastcall=', '-U__x86_64__',
                 '-fpermissive',
                 '-I', str(TESTS / 'neon_shim'), '-I', str(TESTS / 'bone_stubs'), '-I', str(PORT / 'engine'),
                 '-I', str(out)]
        subprocess.run(['g++', *flags, '-w', '-c', str(PORT / 'engine' / 'MatrixStack.cpp'), '-o', str(out / 'stack.o')],
                       check=True)
        subprocess.run(['g++', *flags, '-w', str(TESTS / 'test_place.cpp'), str(out / 'stack.o'), '-o',
                        str(out / 'place')], check=True)
        return subprocess.run([str(out / 'place')]).returncode


if __name__ == '__main__':
    sys.exit(main())
