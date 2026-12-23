#!/usr/bin/env python3
"""Checks calls_patches.py against a Jet2 clone (read only) at JET2_COMMIT: every anchor must occur exactly the stated
number of times after the build's own edits, the GXM renderer's list and the device layer's list, the order the build
applies them in (config.PATCH_LISTS: this list is last).

    python3 check_patches.py --jet2 <clone> [--out <folder outside the repository, for the patched device.cpp>]
"""
import argparse
import importlib.util
import subprocess
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parents[1]
REPO = PORT.parents[1]


def _load_device_check():
    """device/check_patches.py, whose reading and applying of the lists this one follows; under a name of its own, as
    this file has the same name. It puts device/ and build/ on the path."""
    spec = importlib.util.spec_from_file_location('device_check_patches', PORT / 'device' / 'check_patches.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


device_check = _load_device_check()
sys.path.append(str(PORT / 'calls'))
import calls_patches  # noqa: E402


def inside_repository(path):
    """Jet2's text, patched or not, is never written into this repository (it has no licence)."""
    path = path.resolve()
    return path == REPO or REPO in path.parents


def patched_device(jet2, errors):
    """host/device.cpp after every list, in the build's order; errors gets a line for each anchor that does not fit."""
    lists = (('build', device_check.build_host_edits()), ('gxm', device_check.load_gxm_patches()),
             ('device', device_check.device_patches.HOST_EDITS), ('calls', calls_patches.HOST_EDITS))
    files = {'device.cpp': device_check.read(jet2 / 'host', 'device.cpp')}
    for label, edits in lists:
        device_check.apply(files, [edit for edit in edits if edit[0] == 'device.cpp'], label, errors)
    return files['device.cpp']


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--jet2', required=True, type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    if args.out and inside_repository(args.out):
        sys.exit(f'check_patches: {args.out} is inside the repository: no copy of a Jet2 file goes there')

    errors = [f'calls: {edit[0]}: only device.cpp is checked here' for edit in calls_patches.HOST_EDITS
              if edit[0] != 'device.cpp']
    head = subprocess.run(['git', '-c', 'safe.directory=*', '-C', str(args.jet2), 'rev-parse', '--short=7', 'HEAD'],
                          capture_output=True, text=True).stdout.strip()
    if head != calls_patches.JET2_COMMIT:
        errors.append(f'the clone is at {head or "no commit"}, the anchors were written for '
                      f'{calls_patches.JET2_COMMIT}')
    text = patched_device(args.jet2, errors)

    for error in errors:
        print(error)
    if errors:
        raise SystemExit(1)
    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / 'device.cpp').write_text(text, encoding='latin-1')
    print(f'calls patches: {len(calls_patches.HOST_EDITS)} anchors match Jet2 {calls_patches.JET2_COMMIT}, after the '
          "build's, the GXM renderer's and the device layer's edits")


if __name__ == '__main__':
    main()
