"""Writes a host file of Jet2's (sound.cpp or spatial.cpp) as the port's build edits it, for the link tests (run.sh),
outside the repository (Jet2 has no licence): the build's edits and audio/sound_patches.py, then audio/link_patches.py
and audio/listener_patches.py unless --before, then audio/mixer_patches.py unless --before or --today.

    JET2=<clone> python3 patched_sound.py <out file> [--before | --today]

The file is chosen by the out file's name: spatial*.cpp is spatial.cpp, any other is sound.cpp.
"""
import os
import sys
from pathlib import Path

sys.dont_write_bytecode = True
PORT = Path(__file__).resolve().parents[3]
REPOSITORY = PORT.parents[1]
for folder in ('audio', 'build', 'device'):
    sys.path.insert(0, str(PORT / folder))
import check_patches  # noqa: E402
import link_patches  # noqa: E402
import listener_patches  # noqa: E402
import mixer_patches  # noqa: E402
import sound_patches  # noqa: E402

JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))


def patched(name, with_link, with_mixer):
    """The text of the patched host file; the edits' anchors must all match."""
    lists = [check_patches.build_host_edits(), sound_patches.host_edits()]
    if with_link:
        lists += [link_patches.host_edits(), listener_patches.host_edits()]
    if with_mixer:
        lists.append(mixer_patches.host_edits())
    files = {name: check_patches.read(JET2 / 'host', name)}
    errors = []
    for edits in lists:
        check_patches.apply(files, [edit for edit in edits if edit[0] == name], 'sound', errors)
    if errors:
        sys.exit('\n'.join(errors))
    return files[name]


if __name__ == '__main__':
    out = Path(sys.argv[1]).resolve()
    if out == REPOSITORY or REPOSITORY in out.parents:
        sys.exit(f'{out} is inside the repository: no copy of a Jet2 file goes there')
    before, today = '--before' in sys.argv[2:], '--today' in sys.argv[2:]
    name = 'spatial.cpp' if out.name.startswith('spatial') else 'sound.cpp'
    out.write_text(patched(name, not before, not before and not today), encoding='latin-1')
