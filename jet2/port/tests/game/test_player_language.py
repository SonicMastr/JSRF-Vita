"""Writes the host's HostLanguageChosen, as build/edits.py changes it, and ItalianFile into a temporary folder under
$HOME/.cache (they are Jet2's text, never written inside the repository), and builds and runs test_language_chosen.cpp
with them: the two call each other, which one without the other does not show."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='player_language')
JET2, PORT, function_text = PATCHES['JET2'], PATCHES['PORT'], PATCHES['function_text']
ENGLISH, GERMAN, ITALIAN = 1, 3, 5
NOTHING = -1
# what jsrf.ini names, a European disc, the Vita's language, the answer
CASES = [(NOTHING, False, GERMAN, ENGLISH), (NOTHING, True, GERMAN, GERMAN), (NOTHING, True, ITALIAN, ITALIAN),
         (NOTHING, True, ENGLISH, ENGLISH), (GERMAN, True, ITALIAN, GERMAN), (ENGLISH, True, GERMAN, ENGLISH),
         (ITALIAN, True, GERMAN, ITALIAN), (ITALIAN, False, GERMAN, ENGLISH)]


def host_text(name):
    """A host file of the clone after build/edits.py's own edits."""
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(PORT / 'build'))
    import edits
    text = (JET2 / 'host' / name).read_bytes().decode('latin-1').replace('\r\n', '\n')
    for file, old, new, count, why in edits.BUILD_HOST_EDITS:
        if file == name:
            if text.count(old) != count:
                raise AssertionError(f'{name}: {text.count(old)} of the {count} places for: {why}')
            text = text.replace(old, new)
    return text


def main():
    if not (JET2 / 'host' / 'window.cpp').is_file():
        print('SKIP: no Jet2 clone; the language is not chosen')
        return 0
    chosen = function_text(host_text('window.cpp'), 'extern "C" int HostLanguageChosen(void) {')
    italian = function_text(host_text('files.cpp'), 'static std::string ItalianFile(')
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-language-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'language_chosen.inc').write_bytes((chosen + '\n' + italian + '\n').encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), str(TESTS / 'test_language_chosen.cpp'),
                        '-o', str(out / 'language_chosen')], check=True)
        failed = sum(subprocess.run([str(out / 'language_chosen'), *(str(int(value)) for value in case)]).returncode != 0
                     for case in CASES)
    print(f'language chosen: {len(CASES) - failed} of {len(CASES)} right')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
