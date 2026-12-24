"""Writes the game's list walks, without and with the edits of jet2/port/game/game_patches.py's WALK_EDITS, and builds
and runs test_walk_order.cpp on them. The texts are Jet2's, so they are written into a temporary folder under
$HOME/.cache, never inside the repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='walk_order')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
WALK_EDITS = PATCHES['PATCHES']['WALK_EDITS']

WALKS = {
    'JSRF/Event/Action.cpp': ['void CActBase::recursiveExec0Default()', 'void CActBase::recursiveExec1Default()',
                              'void CActBase::drawManyDefault('],
    'JSRF/Event/ActMan.cpp': ['void CActMan::SortListSub(', 'static inline void sortDrawListInline('],
    'JSRF/Effect/CEffectList.cpp': ['void CEffectList::Exec0Default()', 'void CEffectList::Exec1Default()',
                                    'void CEffectList::DrawListDefault('],
}


def cache():
    folder = Path.home() / '.cache'
    folder.mkdir(exist_ok=True)
    return folder


def without_walk_edits(rel, text):
    for name, old, new, count, why in WALK_EDITS:
        if name == rel:
            found = text.count(new)
            assert found == count, f'{rel}: {found} of the {count} places of an edit'
            text = text.replace(new, old)
    return text


def main():
    for rel in sorted({edit[0] for edit in WALK_EDITS}):   # every walk edit's anchor is in its file
        shadow_text(rel)
    original, patched = [], []
    for rel, signatures in WALKS.items():
        text = shadow_text(rel)
        plain = without_walk_edits(rel, text)
        original += [function_text(plain, signature) for signature in signatures]
        patched += [function_text(text, signature) for signature in signatures]
    assert original != patched
    with tempfile.TemporaryDirectory(prefix='jet2-game-walks-', dir=cache()) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes('\n\n'.join(original).encode('latin-1'))
        (out / 'patched.inc').write_bytes('\n\n'.join(patched).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), str(TESTS / 'test_walk_order.cpp'), '-o',
                        str(out / 'walk_order')], check=True)
        return subprocess.run([str(out / 'walk_order')]).returncode


if __name__ == '__main__':
    sys.exit(main())
