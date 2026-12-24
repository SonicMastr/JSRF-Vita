"""The build's steps for the device thread (jet2/port/calls, spec M30-D2): the generated files, the forced header of
Jet2's three device-layer units, what the units' keys hold besides their includes, the trampolines of the waiting
entries and the check that every entry of the device layer is one the table knows."""
import sys

import config
import link

sys.path.append(str(config.PORT / 'calls'))
import check_entries  # noqa: E402
import generate  # noqa: E402

# Jet2's device layer: compiled with the renames. jet2/port/gxm has a textures.cpp of its own, which is not.
DEVICE_LAYER = ('device.cpp', 'textures.cpp', 'shaders.cpp')


def folder(paths):
    """Where the generated files and the trampolines' object are."""
    return paths.out / 'calls'


def prepare(paths):
    generate.write(folder(paths))
    return folder(paths)


def is_host_unit(paths, source):
    return source.parent in (paths.host_source, paths.host_source / 'posix', paths.host_patched)


def is_device_layer(paths, source):
    return source.name in DEVICE_LAYER and is_host_unit(paths, source)


def forced_header(paths, source):
    """The compiler's arguments that rename the device layer's functions and arrays, for those three units only."""
    if not is_device_layer(paths, source):
        return []
    return ['-include', str(folder(paths) / 'rename.h')]


def key_bytes(paths, source):
    """What a host or port unit's key holds besides its quoted includes, so that a change builds it again: calls/'s
    headers and the generated names, and the renames for the device layer (-include is no include the closure sees).
    The game's units see two of them through the XDK's d3d8.h, which compiler.shared_digest hashes for every unit; the
    platform's units see none."""
    port_unit = config.PORT in source.parents and config.PORT / 'platform' not in source.parents
    if not (port_unit or is_host_unit(paths, source)):
        return b''
    read = sorted((config.PORT / 'calls').glob('*.h')) + [folder(paths) / 'waiting_names.h']
    if is_device_layer(paths, source):
        read.append(folder(paths) / 'rename.h')
    return b''.join(header.name.encode() + header.read_bytes() for header in read)


def trampolines(paths):
    """The object of trampolines.S: the real names of the waiting entries."""
    source, obj = folder(paths) / 'trampolines.S', folder(paths) / 'trampolines.o'
    link.check([paths.tool('gcc'), '-c', '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', source, '-o', obj])
    return obj


def check(paths, objects):
    """Stops the build when the objects that are linked and calls/entries.py disagree (check_entries.py)."""
    failures, warnings = check_entries.run(paths, objects)
    for line in warnings + failures:
        print(f'calls: {line}')
    if failures:
        raise SystemExit(f'calls: {len(failures)} problems with the device layer\'s entries (above)')
    print('calls: the device layer\'s entries match calls/entries.py')
