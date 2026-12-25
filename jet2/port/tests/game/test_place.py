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


def statements(old, new):
    """An edit's statements, the game's and the port's, without the lines after them that it keeps (followed)."""
    game, port = old.splitlines(keepends=True), new.splitlines(keepends=True)
    while game and port and game[-1] == port[-1]:
        game.pop()
        port.pop()
    return ''.join(game), ''.join(port)


PLACING = ('jet2_push_placed(', 'jet2_billboard_bone(')   # the port's placing calls


def main():
    if not (JET2 / 'src' / 'JSRF').is_dir():
        print('test_place: skipped, no Jet2 clone')
        return 0
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-place-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        written = []   # each place: the game's statements and the port's
        for rel, signature, places in WALKS:
            text = shadow_text(rel)
            original, patched = function_text(without_edits(rel, text), signature), function_text(text, signature)
            assert sum(patched.count(call) for call in PLACING) == places, f'{rel}: not {places} places'
            for name, old, new, count, why in EDITS:
                if name == rel and any(call in new for call in PLACING):
                    game, port = statements(old, new)
                    assert original.count(game) >= count and patched.count(port) == count, f'{rel}: {why}'
                    written += [(game, port)] * count
        assert len(written) == sum(places for rel, signature, places in WALKS)
        with open(out / 'places.inc', 'wb') as places_inc:
            for n, (game, port) in enumerate(written):
                places_inc.write(f'void game{n}() {{\n{game}}}\nvoid port{n}() {{\n{port}}}\n'.encode('latin-1'))
        names = ', '.join(f'{{&Walk::game{n}, &Walk::port{n}}}' for n in range(len(written)))
        (out / 'table.inc').write_bytes(f'void (Walk::*const kPlaces[][2])() = {{{names}}};\n'.encode('latin-1'))
        for name, rel, signature in [('model', PLACE['HELPERS'], 'int TestModelVisible('),
                                     ('mesh', PLACE['MESH_DRAW'], 'BOOL IsMeshVisible(')]:
            text = shadow_text(rel)
            for way, source in (('game', without_edits(rel, text)), ('port', text)):
                (out / f'{name}_{way}.inc').write_bytes(function_text(source, signature).encode('latin-1'))
        player = shadow_text(PLACE['PLAYER'])
        (out / 'fade.inc').write_bytes(function_text(player, 'int CActBase::GetFadeInView(').encode('latin-1'))
        draw = function_text(player, 'void PickupList::DrawListDefault(')
        start = draw.index('float jet2_z;')
        start = draw.rfind('\n', 0, start) + 1
        end = draw.index('{   // [jet2/port/game]', start)   # the pickup's placing
        passed = draw[start:draw.rfind('\n', 0, end) + 1]
        assert 'jet2_translated_visible(' in passed
        (out / 'passed.inc').write_bytes(passed.encode('latin-1'))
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
