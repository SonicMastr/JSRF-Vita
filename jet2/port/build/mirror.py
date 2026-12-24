#!/usr/bin/env python3
"""mirror.py <from> <to> <name> [<name>...]: makes <to>/<name> the same as <from>/<name>, for files and folders.

scripts/jet2_port_build.sh builds from such copies when the sources are on a Windows drive: WSL reads those through a
file server, a file at a time, and the build reads thousands. A file is copied when its size or its time differs. Files
that are gone from <from> go from <to>, which has to be a folder this program made (its mark is in it) or a new one."""
import os
import shutil
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

MARK = '.jet2-mirror'
LEFT_OUT = {'__pycache__', '.git', 'tests'}


def listed(root, name):
    """The files under root/name, relative to root."""
    top = os.path.join(root, name)
    if os.path.isfile(top):
        return [name]
    if not os.path.isdir(top):
        raise SystemExit(f'mirror: {top} is not there')
    found = []
    for folder, folders, files in os.walk(top):
        folders[:] = [f for f in folders if f not in LEFT_OUT]
        found += [os.path.relpath(os.path.join(folder, file), root) for file in files]
    return found


def same(one, other):
    try:
        there = os.stat(other)
    except OSError:
        return False
    return one.st_size == there.st_size and one.st_mtime_ns == there.st_mtime_ns


def mirror(source, target, names):
    """Returns (files, copied, removed)."""
    source, target = Path(source), Path(target)
    if target.exists() and any(target.iterdir()) and not (target / MARK).is_file():
        raise SystemExit(f'mirror: {target} is not a folder of this program')
    target.mkdir(parents=True, exist_ok=True)
    (target / MARK).touch()

    def copy(relative):
        here, there = source / relative, target / relative
        status = os.stat(here)
        if same(status, there):
            return 0
        there.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(here, there)
        os.utime(there, ns=(status.st_atime_ns, status.st_mtime_ns))
        return 1

    wanted = [relative for name in names for relative in listed(source, name)]
    with ThreadPoolExecutor(16) as pool:
        copied = sum(pool.map(copy, wanted))
    keep, removed = {MARK, *wanted}, 0
    for folder, _, files in os.walk(target):
        for file in files:
            path = os.path.join(folder, file)
            if os.path.relpath(path, target) not in keep:
                os.unlink(path)
                removed += 1
    return len(wanted), copied, removed


if __name__ == '__main__':
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    files, copied, removed = mirror(sys.argv[1], sys.argv[2], sys.argv[3:])
    print(f'mirror: {sys.argv[2]}: {files} files, {copied} copied, {removed} removed')
