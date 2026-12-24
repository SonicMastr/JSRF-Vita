#!/usr/bin/env python3
"""Cross-unit inlining of the game's units with LLVM's ThinLTO.

VitaSDK's GNU ld cannot read LLVM bitcode, so ThinLTO runs here (libLTO's C interface) and hands ld one ordinary object
per unit, which the rest of the link treats like any other. The game's units are bitcode when config.GAME_LTO is set
(compiler.py); the host's, the platform's and the port's are not and are never inlined.

Two rules keep the link's meaning:
  - every symbol a unit defines and does not keep to itself is preserved: the host's code, the aliases of link.py and
    the objcopy renames name them;
  - a unit that defines a name the host's side also defines (the link takes the host's, the first) is left out of
    ThinLTO and compiled by itself, so no other unit can inline the game's copy.

ThinLTO's back end does not see the units' -fno-vectorize and -fno-slp-vectorize and vectorizes by default. NEON's
floats flush denormals to zero and replace NaNs, which the game's do not, so it is told not to (BACK_END_OPTIONS).

libLTO keeps the objects of units that did not change, nor anything they inline, in a cache. Its key leaves out
BACK_END_OPTIONS, so the cache's folder is named by them, the processor and the library (cache_folder).

libLTO runs in a process of its own (this file with a job as its argument), so a crash of it fails the build."""
import ctypes
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

import layout

LIBRARY = '/usr/lib/llvm-18/lib/libLTO.so.18.1'   # Ubuntu's, of the clang that compiles the units
CPU = b'cortex-a9'
PIC_MODEL_STATIC = 0
BACK_END_OPTIONS = [b'-vectorize-loops=false', b'-vectorize-slp=false', layout.BACK_END_SECTIONS]
# lto_symbol_attributes (llvm-c/lto.h)
DEFINITION_MASK, UNDEFINED, WEAK_UNDEFINED = 0x700, 0x400, 0x500
SCOPE_MASK, SCOPE_INTERNAL = 0x3800, 0x800


class ObjectBuffer(ctypes.Structure):
    _fields_ = [('data', ctypes.c_void_p), ('size', ctypes.c_size_t)]


def load_library():
    lto = ctypes.CDLL(LIBRARY)
    pointer, name, size = ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t
    signatures = {
        'lto_module_create_from_memory': (pointer, [name, size]),
        'lto_module_get_num_symbols': (ctypes.c_uint, [pointer]),
        'lto_module_get_symbol_name': (name, [pointer, ctypes.c_uint]),
        'lto_module_get_symbol_attribute': (ctypes.c_uint, [pointer, ctypes.c_uint]),
        'lto_module_dispose': (None, [pointer]),
        'lto_get_error_message': (name, []),
        'thinlto_create_codegen': (pointer, []),
        'thinlto_debug_options': (None, [ctypes.POINTER(name), ctypes.c_int]),
        'thinlto_codegen_add_module': (None, [pointer, name, name, ctypes.c_int]),
        'thinlto_codegen_add_must_preserve_symbol': (None, [pointer, name, ctypes.c_int]),
        'thinlto_codegen_set_cpu': (None, [pointer, name]),
        'thinlto_codegen_set_pic_model': (ctypes.c_bool, [pointer, ctypes.c_int]),
        'thinlto_codegen_set_cache_dir': (None, [pointer, name]),
        'thinlto_codegen_process': (None, [pointer]),
        'thinlto_module_get_num_objects': (ctypes.c_uint, [pointer]),
        'thinlto_module_get_object': (ObjectBuffer, [pointer, ctypes.c_uint]),
    }
    for function, (result, arguments) in signatures.items():
        entry = getattr(lto, function)
        entry.restype, entry.argtypes = result, arguments
    return lto


def defined_symbols(lto, data):
    """The names a bitcode module defines and others may see."""
    module = lto.lto_module_create_from_memory(data, len(data))
    if not module:
        raise SystemExit(f'thinlto: {lto.lto_get_error_message().decode()}')
    names = []
    for index in range(lto.lto_module_get_num_symbols(module)):
        attribute = lto.lto_module_get_symbol_attribute(module, index)
        if attribute & DEFINITION_MASK in (UNDEFINED, WEAK_UNDEFINED) or attribute & SCOPE_MASK == SCOPE_INTERNAL:
            continue
        names.append(lto.lto_module_get_symbol_name(module, index))
    lto.lto_module_dispose(module)
    return names


def cache_folder(top, options=None, cpu=CPU, library=LIBRARY):
    """Where libLTO keeps objects made with these options, by this library."""
    made_by = Path(library).resolve().stat()
    key = [[o.decode() for o in options or BACK_END_OPTIONS], cpu.decode(), made_by.st_size, made_by.st_mtime_ns]
    return Path(top) / hashlib.sha256(json.dumps(key).encode()).hexdigest()[:16]


def write_if_other(path, data):
    """Leaves an object that is the same as it was, with its time: the link's step before it skips those."""
    if not (path.is_file() and path.read_bytes() == data):
        path.write_bytes(data)


def run_job(job):
    """The libLTO process: the units of job['modules'] to the objects job['objects']."""
    os.sched_setaffinity(0, sorted(os.sched_getaffinity(0))[:job['jobs']])   # libLTO takes a thread per processor
    lto = load_library()
    lto.thinlto_debug_options((ctypes.c_char_p * len(BACK_END_OPTIONS))(*BACK_END_OPTIONS), len(BACK_END_OPTIONS))
    overridden = {name.encode() for name in job['overridden']}
    generator = lto.thinlto_create_codegen()
    keep = []   # libLTO reads the modules' bytes until it is done
    natives = []
    for module, target in zip(job['modules'], job['objects']):
        data = Path(module).read_bytes()
        names = defined_symbols(lto, data)
        if overridden.intersection(names):
            natives.append([module, target])
            continue
        identifier = module.encode()
        keep += [data, identifier]
        lto.thinlto_codegen_add_module(generator, identifier, data, len(data))
        for name in names:
            lto.thinlto_codegen_add_must_preserve_symbol(generator, name, len(name))
    lto.thinlto_codegen_set_cpu(generator, CPU)
    lto.thinlto_codegen_set_pic_model(generator, PIC_MODEL_STATIC)
    cache = cache_folder(job['cache'])
    cache.mkdir(parents=True, exist_ok=True)
    lto.thinlto_codegen_set_cache_dir(generator, str(cache).encode())   # libLTO drops what is unused for a week
    lto.thinlto_codegen_process(generator)
    # the objects come in the order the modules went in
    targets = [target for module, target in zip(job['modules'], job['objects']) if [module, target] not in natives]
    count = lto.thinlto_module_get_num_objects(generator)
    if count != len(targets):
        raise SystemExit(f'thinlto: {count} objects for {len(targets)} modules')
    for index, target in enumerate(targets):
        buffer = lto.thinlto_module_get_object(generator, index)
        write_if_other(Path(target), ctypes.string_at(buffer.data, buffer.size))
    Path(job['natives']).write_text(json.dumps(natives))


def strong_definitions(nm, objects):
    names = set()
    listing = subprocess.run([nm, '-g', '--defined-only', *map(str, objects)], capture_output=True, text=True,
                             check=True).stdout
    for line in listing.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in 'TDBR':
            names.add(parts[2])
    return names


def native(paths, bitcode, host_objects, flags):
    """The game's native objects from its bitcode, in paths.objects/'game-lto'. flags: the units' compile flags."""
    out = paths.objects / 'game-lto'
    out.mkdir(parents=True, exist_ok=True)
    targets = [out / (module.stem + '.o') for module in bitcode]
    for stale in set(out.glob('*.o')) - set(targets):
        stale.unlink()
    job = {'modules': [str(m) for m in bitcode], 'objects': [str(t) for t in targets],
           'overridden': sorted(strong_definitions(paths.tool('nm'), host_objects)), 'jobs': paths.jobs,
           'natives': str(paths.out / 'lto-natives.json'), 'cache': str(paths.out / 'lto-cache')}
    job_file = paths.out / 'lto-job.json'
    job_file.write_text(json.dumps(job))
    result = subprocess.run([sys.executable, __file__, str(job_file)])
    if result.returncode:
        raise SystemExit(f'thinlto: libLTO failed ({result.returncode})')
    natives = json.loads(Path(job['natives']).read_text())
    for module, target in natives:
        subprocess.run(['clang', *flags, '-x', 'ir', module, '-c', '-o', target], check=True)
    print(f'thinlto: {len(bitcode) - len(natives)} units inlined across, {len(natives)} compiled alone '
          f'(they define a name the host defines too)')
    return targets


if __name__ == '__main__':
    run_job(json.loads(Path(sys.argv[1]).read_text()))
