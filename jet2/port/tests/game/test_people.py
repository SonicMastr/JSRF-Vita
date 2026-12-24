"""Writes the game's walks of a stage's people and the element functions they call, without and with the edits of
jet2/port/game/people_patches.py, and builds and runs test_people.cpp on them. The texts are Jet2's, so they are
written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='people')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
EDITS = runpy.run_path(str(TESTS.parents[1] / 'game' / 'people_patches.py'))['GAME_EDITS']

FUNCTIONS = {
    'JSRF/Effect/CEffectList.cpp': [
        'CEffectList::CEffectList(', 'CEffectList::~CEffectList()', 'void CEffectList::Exec0Default()',
        'void CEffectList::Exec1Default()', 'void CEffectList::DrawListDefault('],
    'JSRF/Effect/ScatterEffect.cpp': [
        'void CScatterEffect_MAYBE::Update()', 'void CScatterEffect_MAYBE::Draw()',
        'int CScatterEffect_MAYBE::GetVisibility(', 'void CScatterEffect_MAYBE::DrawShadow_MAYBE()',
        'void CScatterEffect_MAYBE::DrawSecondPass_MAYBE()'],
    'JSRF/Mission/Progress.cpp': ['void Progress::Animate('],
}


def cache():
    folder = Path.home() / '.cache'
    folder.mkdir(exist_ok=True)
    return folder


def without_edits(rel, text):
    for name, old, new, count, why in EDITS:
        if name == rel:
            found = text.count(new)
            assert found == count, f'{rel}: {found} of the {count} places of an edit'
            text = text.replace(new, old)
    return text


def main():
    assert {edit[0] for edit in EDITS} <= set(FUNCTIONS), 'an edited file the test does not compile'
    original, patched = [], []
    for rel, signatures in FUNCTIONS.items():
        text = shadow_text(rel)
        plain = without_edits(rel, text)
        original += [function_text(plain, signature) for signature in signatures]
        patched += [function_text(text, signature) for signature in signatures]
    assert original != patched
    with tempfile.TemporaryDirectory(prefix='jet2-people-', dir=cache()) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes('\n\n'.join(original).encode('latin-1'))
        (out / 'patched.inc').write_bytes('\n\n'.join(patched).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O1', '-g', '-w', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I', str(TESTS / 'neon_shim'), '-I', str(out),
                        str(TESTS / 'test_people.cpp'), '-o',
                        str(out / 'people')], check=True)
        return subprocess.run([str(out / 'people')]).returncode


if __name__ == '__main__':
    sys.exit(main())
