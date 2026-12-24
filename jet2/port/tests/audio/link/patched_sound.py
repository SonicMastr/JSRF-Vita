"""Writes Jet2's host/sound.cpp as the port's build edits it, for the link tests (../run.sh), outside the repository
(Jet2 has no licence): the build's edits, audio/sound_patches.py, and unless --before, audio/link_patches.py and
audio/listener_patches.py.

    JET2=<clone> python3 patched_sound.py <out file> [--before]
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
import sound_patches  # noqa: E402

JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))


def patched(with_link):
    """The text of the patched sound.cpp; the edits' anchors must all match."""
    lists = [[edit for edit in check_patches.build_host_edits() if edit[0] == 'sound.cpp'], sound_patches.host_edits()]
    if with_link:
        lists.append(link_patches.host_edits())
        lists.append(listener_patches.host_edits())
    files = {'sound.cpp': check_patches.read(JET2 / 'host', 'sound.cpp')}
    errors = []
    for edits in lists:
        check_patches.apply(files, edits, 'sound', errors)
    if errors:
        sys.exit('\n'.join(errors))
    return files['sound.cpp']


if __name__ == '__main__':
    out = Path(sys.argv[1]).resolve()
    if out == REPOSITORY or REPOSITORY in out.parents:
        sys.exit(f'{out} is inside the repository: no copy of a Jet2 file goes there')
    out.write_text(patched('--before' not in sys.argv[2:]), encoding='latin-1')
