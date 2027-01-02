#!/usr/bin/env python3
"""Checks device_patches.py against a Jet2 clone (read only) at JET2_COMMIT: every anchor of a host file must occur
exactly the stated number of times after the build's own HOST_EDITS and in either order with the GXM renderer's
(jet2/port/gxm/device_patches.py), and every replaced piece must still be there for theirs. The AFTER_GXM edits change
text the GXM list brings in, so they are checked after it only. The game edits are checked
against the shadow tree when one is given (--shadow <out>/src).

    python3 check_patches.py --jet2 <clone> [--shadow <build folder>/src] [--out <folder for the patched copies>]
"""
import argparse
import runpy
import subprocess
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PORT / 'device'))
sys.path.insert(0, str(PORT / 'build'))
import device_patches  # noqa: E402


def load_gxm_patches():
    # by its path: the other list of that name is imported already
    scope = runpy.run_path(str(PORT / 'gxm' / 'device_patches.py'))
    return [(file, old, new, 1, 'gxm') for file, old, new in scope['DEVICE_PATCHES']]


def build_host_edits():
    """edits.py's own HOST_EDITS, without the patch lists it appends to them."""
    import edits
    return list(edits.BUILD_HOST_EDITS)


def apply(files, edits, label, errors):
    for name, old, new, count, why in edits:
        text = files[name]
        found = text.count(old)
        if found != count:
            errors.append(f'{label}: {name}: {found} of {old!r}, not {count} ({why})')
            continue
        files[name] = text.replace(old, new)


def read(root, name):
    return (root / name).read_text(encoding='latin-1').replace('\r\n', '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--jet2', required=True, type=Path)
    parser.add_argument('--shadow', type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()

    errors = []
    head = subprocess.run(['git', '-C', str(args.jet2), 'rev-parse', '--short=7', 'HEAD'], capture_output=True,
                          text=True).stdout.strip()
    if head != device_patches.JET2_COMMIT:
        errors.append(f'the clone is at {head or "no commit"}, the anchors were written for '
                      f'{device_patches.JET2_COMMIT}')

    host = args.jet2 / 'host'
    base = build_host_edits()
    gxm = [edit for edit in load_gxm_patches() if edit[0].endswith('.cpp')]
    names = sorted({edit[0] for edit in [*base, *gxm, *device_patches.HOST_EDITS]})
    independent = [edit for edit in device_patches.HOST_EDITS if edit not in device_patches.AFTER_GXM]
    original = {name: read(host, name) for name in names}

    for order, lists in (('build, device', [base, independent]),
                         ('build, gxm, device', [base, gxm, device_patches.HOST_EDITS]),
                         ('build, device, gxm', [base, independent, gxm])):
        files = dict(original)
        for edits in lists:
            apply(files, edits, order, errors)
        if order == 'build, gxm, device' and args.out:
            args.out.mkdir(parents=True, exist_ok=True)
            for name in ('device.cpp', 'textures.cpp', 'shaders.cpp', 'window.cpp'):
                (args.out / name).write_text(files[name], encoding='latin-1')

    checked = len(device_patches.HOST_EDITS)
    if args.shadow:
        names = sorted({edit[0] for edit in device_patches.GAME_EDITS})
        files = {name: read(args.shadow, name) for name in names}
        if any('jet2_memory_' in text for text in files.values()):
            errors.append('the shadow tree is already patched: check one made without the device edits')
        else:
            apply(files, device_patches.GAME_EDITS, 'game', errors)
            checked += len(device_patches.GAME_EDITS)

    for error in errors:
        print(error)
    if not errors:
        print(f'device patches: {checked} anchors match Jet2 {device_patches.JET2_COMMIT}, apart from the build\'s and '
              'the GXM renderer\'s')
    raise SystemExit(1 if errors else 0)


if __name__ == '__main__':
    main()
