#!/usr/bin/env python3
"""Stops the build when the device layer's symbols and the table (entries.py) disagree (spec M30-D1): a symbol another
object uses that the table does not know, a rename that did not happen (the forced header was not applied), or a
jet2dev_ function the device layer no longer defines (Jet2 removed or renamed it). A listed symbol nobody uses any more
is only a warning.

    python3 check_entries.py [--build <the port's build folder>] [--sdk <VitaSDK>]

The build folder is $JET2_PORT_BUILD or $HOME/.cache/jet2-port; its objects are read, nothing is written."""
import argparse
import os
import re
import sys
from pathlib import Path

import entries

sys.path.append(str(Path(__file__).resolve().parents[1] / 'build'))
import link  # noqa: E402  (its symbols() is the port's reading of nm)

# The device layer's three units; of the objects linked, those of Jet2's host/ with these names (jet2/port/gxm has a
# textures.cpp of its own).
DEVICE_OBJECTS = ('device.cpp.o', 'textures.cpp.o', 'shaders.cpp.o')

RENAMED_KINDS = ('recorded', 'game', 'waiting', 'waiting_cxx', 'split')

# Shared C++ runtime code (the standard library's templates, clang's own helper) that a device-layer object may happen to
# hold and another object use. The compiler chooses which, so these names are no entry whether or not the table lists
# them: it lists six of them as examples (entries.py).
RUNTIME_PREFIXES = ('_ZNSt', '_ZSt', '_ZNKSt', '_ZN9__gnu_cxx', '__clang_')


def renamed_symbol(symbol):
    """The symbol Jet2's function gets from the forced header: a C name is prefixed; in a C++ name the prefix goes into
    the mangled name, behind its length (_Z12HostSetVSyncb -> _Z20jet2dev_HostSetVSyncb)."""
    mangled = re.match(r'_Z(\d+)(.*)', symbol)
    if not mangled:
        return f'jet2dev_{symbol}'
    length, rest = int(mangled.group(1)), mangled.group(2)
    name = f'jet2dev_{rest[:length]}'
    return f'_Z{len(name)}{name}{rest[length:]}'


def problems(defined, used):
    """defined: the global names the device layer's objects define; used: the names the other objects need. One line a
    problem."""
    lines = []
    real, known = set(), set(entries.ADDED_BY_EDITS)
    for symbol, name, kind, _ in entries.ENTRIES:
        if kind not in RENAMED_KINDS:
            known.add(symbol)
            continue
        real.add(symbol)
        renamed = renamed_symbol(symbol)
        known.add(renamed)
        if symbol in defined:
            lines.append(f'{symbol} is still defined under its real name: the forced header rename.h was not applied')
        elif renamed not in defined:
            lines.append(f'{renamed} is not defined by the device layer: Jet2 removed or renamed {name}')
    for symbol in sorted(defined & used):
        if symbol not in known and symbol not in real and not symbol.startswith(RUNTIME_PREFIXES):
            lines.append(f'{symbol} is defined by the device layer and used elsewhere but is not in calls/entries.py')
    return lines


def unused(used):
    """One warning line for each listed entry that no other object needs any more."""
    return [f'warning: {symbol} is in calls/entries.py but no object uses it'
            for symbol, _, kind, _ in entries.ENTRIES if kind != 'not_an_entry' and symbol not in used]


def run(paths, objects):
    """Checks the objects that are linked, the device layer's among them. paths: anything with tool('nm'). Returns
    (failures, warnings)."""
    device = [o for o in objects if o.parent.name == 'host' and o.name in DEVICE_OBJECTS]
    missing = sorted(set(DEVICE_OBJECTS) - {o.name for o in device})
    if missing:
        return [f'the device layer\'s object {name} is missing: did it fail to compile?' for name in missing], []
    others = [o for o in objects if o not in device]
    _, defined = link.symbols(paths, device)
    undefined, _ = link.symbols(paths, others)
    used = set().union(*undefined.values())
    return problems(defined, used), unused(used)


class Tools:
    def __init__(self, sdk):
        self.sdk = Path(sdk)

    def tool(self, name):
        return str(self.sdk / 'bin' / f'arm-vita-eabi-{name}')


def main():
    default_build = os.environ.get('JET2_PORT_BUILD', str(Path.home() / '.cache' / 'jet2-port'))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build', type=Path, default=Path(default_build))
    parser.add_argument('--sdk', type=Path, default=Path(os.environ.get('VITASDK', '/usr/local/vitasdk')))
    args = parser.parse_args()
    objects = []
    for pattern in ('link/host/*.o', 'link/game/*.o', 'obj/port/*.o', 'obj/platform/*.o', 'calls/*.o'):
        objects += sorted(args.build.glob(pattern))
    if not objects:
        sys.exit(f'check_entries: no objects in {args.build}')
    failures, warnings = run(Tools(args.sdk), objects)
    for line in warnings + failures:
        print(line)
    if failures:
        sys.exit(f'check_entries: {len(failures)} problems')
    print(f'check_entries: {len(entries.ENTRIES)} entries match the {len(objects)} objects of {args.build}')


if __name__ == '__main__':
    main()
