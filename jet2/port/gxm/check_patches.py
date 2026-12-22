#!/usr/bin/env python3
"""Checks device_patches.py against the user's Jet2 clone: every anchor is found exactly once, at the commit the
patches were written for. Reads the clone only.

  python3 check_patches.py [--jet2 DIR] [--port-edits FILE] [--out DIR]

--port-edits: jet2/port/build/edits.py of the port build, whose HOST_EDITS of the same files are applied first, to
show the two sets do not collide. --out: writes the patched files there (for a compile check).
"""
import argparse
import os
import pathlib
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import device_patches  # noqa: E402

CLONES = [r'C:\Users\jaylo\jsrf-ref\Jet2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2']


def find_clone(asked):
    for name in [asked, os.environ.get('JET2'), *CLONES]:
        if name and (pathlib.Path(name) / 'host' / 'gpu.h').is_file():
            return pathlib.Path(name)
    raise SystemExit('check_patches: no Jet2 clone (give --jet2 or set JET2)')


def port_edits(path):
    """HOST_EDITS of the port build's edits.py, as {file: [(text, replacement, count)]}."""
    names = {}
    exec(compile(pathlib.Path(path).read_text(encoding='utf-8'), path, 'exec'), names)
    edits = {}
    for name, old, new, count, _why in names['HOST_EDITS']:
        edits.setdefault(name, []).append((old, new, count))
    return edits


def apply(text, old, new, count, where):
    found = text.count(old)
    if found != count:
        raise SystemExit(f'check_patches: {where}: found {found} times, expected {count}: {old!r}')
    return text.replace(old, new)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--jet2')
    parser.add_argument('--port-edits')
    parser.add_argument('--out')
    args = parser.parse_args()
    clone = find_clone(args.jet2)

    commit = subprocess.run(['git', '-c', 'safe.directory=*', '-C', str(clone), 'rev-parse', 'HEAD'],
                            capture_output=True, text=True, check=True).stdout.strip()
    if not commit.startswith(device_patches.JET2_COMMIT):
        raise SystemExit(f'check_patches: the clone is at {commit[:7]}, the patches were written for '
                         f'{device_patches.JET2_COMMIT}')

    before = port_edits(args.port_edits) if args.port_edits else {}
    files = {}
    for name, old, new in device_patches.DEVICE_PATCHES:
        if name not in files:
            # read as patch_source.py reads: latin-1, any line ending
            files[name] = (clone / 'host' / name).read_text(encoding='latin-1')
            for port_old, port_new, count in before.get(name, []):
                files[name] = apply(files[name], port_old, port_new, count, f'{name} (port edit)')
        # the anchor must be unique in the clone's file itself, not only after the earlier entries
        original = (clone / 'host' / name).read_text(encoding='latin-1')
        if original.count(old) != 1:
            raise SystemExit(f'check_patches: {name}: {original.count(old)} places in the clone for {old!r}')
        files[name] = apply(files[name], old, new, 1, name)

    if args.out:
        out = pathlib.Path(args.out)
        out.mkdir(parents=True, exist_ok=True)
        for name, text in files.items():
            (out / name).write_text(text, encoding='latin-1', newline='\n')
    print(f'check_patches: {len(device_patches.DEVICE_PATCHES)} anchors, each found once in Jet2 {commit[:7]}')


if __name__ == '__main__':
    main()
