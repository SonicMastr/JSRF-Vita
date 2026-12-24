#!/usr/bin/env python3
"""Writes the patched Jet2 sources that parts_test.cpp compiles for the PC, into a folder outside the repository
(Jet2 has no licence: nothing of it is kept here):

  <out>/host/   every host file the lists touch, after the build's own edits, the GXM renderer's, the device layer's
                and the call engine's, in the build's order
  <out>/calls/  the headers generate.py writes for the call engine
  <out>/pc/     intrin.h without <arm_neon.h>

    python3 write_patched.py <Jet2 clone> <out>
"""
import importlib.util
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parents[3]
REPO = PORT.parents[1]


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    jet2, out = Path(sys.argv[1]), Path(sys.argv[2])
    calls_check = _load('calls_check_patches', PORT / 'calls' / 'check_patches.py')
    if calls_check.inside_repository(out):
        sys.exit(f'write_patched: {out} is inside the repository: no copy of a Jet2 file goes there')
    device_check = calls_check.device_check
    calls_patches = calls_check.calls_patches
    import generate   # calls/, on the path since check_patches was loaded

    lists = (('build', device_check.build_host_edits()), ('gxm', device_check.load_gxm_patches()),
             ('device', device_check.device_patches.HOST_EDITS), ('calls', calls_patches.HOST_EDITS))
    files = {name: device_check.read(jet2 / 'host', name)
             for name in sorted({edit[0] for _, edits in lists for edit in edits})}
    errors = []
    for label, edits in lists:
        device_check.apply(files, edits, label, errors)
    if errors:
        sys.exit('\n'.join(errors))
    for name, text in files.items():
        path = out / 'host' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='latin-1')
    generate.write(out / 'calls')

    intrin = (PORT / 'include' / 'intrin.h').read_text()
    (out / 'pc').mkdir(parents=True, exist_ok=True)
    (out / 'pc' / 'intrin.h').write_text(intrin.replace('#include <arm_neon.h>\n', ''))


if __name__ == '__main__':
    main()
