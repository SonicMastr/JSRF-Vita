"""Compiles the game's units (in three steps, for x86's float-to-integer results) and the host's.

An object is kept while its flags, its unit and every file the unit includes by a quoted name are unchanged (and, for
the host's and the port's units, what calls_step.key_bytes adds)."""
import hashlib
import json
import subprocess
from concurrent.futures import ThreadPoolExecutor

import calls_step
import config
import flags
import patch_xdk
import units


def key_of(build, command, source, shared, extra=b''):
    digest = hashlib.sha256(json.dumps(command).encode())
    digest.update(shared)
    digest.update(extra)
    for path in sorted(build.closure(source.resolve(), set())):
        digest.update(str(path).encode())
        digest.update(path.read_bytes())
    return digest.hexdigest()


def shared_digest(paths):
    """What every unit sees besides its own includes: the forced headers and the XDK's."""
    digest = hashlib.sha256()
    folders = [config.PORT / 'include', paths.jet2 / 'x64' / 'include', paths.xdk_copy,
               paths.jet2 / 'host', paths.host_patched, config.PORT / 'platform', config.PORT / 'gxm', config.PORT / 'host', config.PORT / 'device',
               config.PORT / 'digest']
    for folder in folders:
        for path in sorted(folder.rglob('*.h')):
            digest.update(path.name.encode())
            digest.update(path.read_bytes())
    # the XDK copy's d3d8.h includes these of calls/ (patch_xdk.d3d8), and closure() does not follow -idirafter
    for name in patch_xdk.MARK_HEADERS:
        digest.update(name.encode())
        digest.update((config.PORT / 'calls' / name).read_bytes())
    digest.update((config.PORT / 'build' / 'x86_float_casts.py').read_bytes())
    if config.SAMPLE_PROFILE:   # the flag names the file; a new profile at the same place compiles everything again
        digest.update(config.SAMPLE_PROFILE.read_bytes())
    return digest.digest()


def run(command, log):
    result = subprocess.run(command, capture_output=True, text=True, errors='replace')
    if result.returncode:
        log.write_text(result.stdout + result.stderr)
    return result.returncode == 0


def compile_game_unit(paths, source, obj, log, base):
    """Optimized IR, then x86_float_casts.py, then code generation alone (no IR passes again). With
    config.GAME_LTO the last step makes ThinLTO bitcode instead, which needs the passes (they name the aliases its
    summary lists); they and ThinLTO's cannot fold the rewritten conversions back, which would make a value defined
    where the rewrite's is (negative input) into an undefined one."""
    if source.suffix == '.cpp':
        compiler = ['clang++', '-std=gnu++17', '-Wno-c++11-narrowing']
    else:
        compiler = ['clang', '-std=gnu99']
    ir, fixed = obj.with_suffix('.ll'), obj.with_suffix('.x86.ll')
    try:
        return (run([*compiler, *base, '-emit-llvm', '-S', str(source), '-o', str(ir)], log)
                and run(['python3', str(config.PORT / 'build' / 'x86_float_casts.py'), str(ir), str(fixed)], log)
                and run(['clang', *base, *last_step(), '-c', '-x', 'ir', str(fixed), '-o', str(obj)], log))
    finally:
        ir.unlink(missing_ok=True)
        fixed.unlink(missing_ok=True)


def last_step():
    return ['-flto=thin'] if config.GAME_LTO else ['-Xclang', '-disable-llvm-passes']


def compile_all(build, paths, kind):
    """kind is 'game', 'host', 'platform' or 'port'. Returns (objects, {relative source name: log path} of the
    failures)."""
    if kind == 'game':
        sources, root, base = units.game_units(paths), paths.source, flags.game(paths)
    elif kind == 'host':
        sources, root, base = units.host_units(paths), None, flags.host(paths)
    elif kind == 'platform':
        sources, root, base = units.platform_units(), config.PORT / 'platform' / 'src', flags.platform(paths)
    else:
        sources, root, base = units.port_units(), config.PORT, flags.host(paths)
    out, logs = paths.objects / kind, paths.logs / kind
    out.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    shared = shared_digest(paths)
    bitcode = kind == 'game' and config.GAME_LTO

    def relative(source):
        return source.relative_to(root or units.host_root(paths, source))

    def name_of(source):
        return units.object_name(source, root or units.host_root(paths, source))

    def artifact_of(source):   # what the unit is compiled to: an object, or ThinLTO's bitcode
        name = name_of(source)
        return name[:-2] + '.bc' if bitcode else name

    def one(source):
        obj = out / artifact_of(source)
        log = logs / (name_of(source)[:-2] + '.err')
        stamp = obj.with_suffix('.key')
        # Jet2's device layer is compiled with the generated renames; its key and our units' hold calls/'s headers
        forced = [] if kind == 'game' else calls_step.forced_header(paths, source)
        extra = b'' if kind == 'game' else calls_step.key_bytes(paths, source)
        command = [*base, *forced]
        key = key_of(build, [*command, *(last_step() if kind == 'game' else [])], source, shared, extra)
        log.unlink(missing_ok=True)
        if obj.exists() and stamp.exists() and stamp.read_text() == key:
            return source, obj
        obj.unlink(missing_ok=True)
        if kind == 'game':
            ok = compile_game_unit(paths, source, obj, log, base)
        else:
            ok = run(['clang++', *command, '-c', str(source), '-o', str(obj)], log)
        if not ok:
            return source, None
        stamp.write_text(key)
        return source, obj

    with ThreadPoolExecutor(paths.jobs) as pool:
        results = list(pool.map(one, sources))
    objects = [obj for _, obj in results if obj]
    failed = {relative(source).as_posix(): logs / (name_of(source)[:-2] + '.err')
              for source, obj in results if not obj}
    # An object of a source that is gone must not be linked.
    wanted = {artifact_of(source) for source in sources}
    for stale in [*out.glob('*.o'), *out.glob('*.bc')]:
        if stale.name not in wanted:
            stale.unlink()
    print(f'{kind}: {len(objects)} of {len(sources)} units compiled')
    return objects, failed
