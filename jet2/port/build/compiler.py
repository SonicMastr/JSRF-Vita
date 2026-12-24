"""Compiles the game's units (in three steps, for x86's float-to-integer results) and the host's.

An object is used again while its command, its unit and every file the compiler read for it are unchanged
(unit_cache.py)."""
import hashlib
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor

import calls_step
import config
import flags
import unit_cache
import units


def tools_of(kind):
    """What stands for the programs a unit goes through, and for the inputs that are no include."""
    version = subprocess.run(['clang', '--version'], capture_output=True, text=True, check=True).stdout
    digest = hashlib.sha256(version.encode())
    if kind == 'game':
        digest.update((config.PORT / 'build' / 'x86_float_casts.py').read_bytes())
    if config.SAMPLE_PROFILE:   # the flag names the file; a new profile at the same place compiles everything again
        digest.update(config.SAMPLE_PROFILE.read_bytes())
    return digest.hexdigest()


def searched_folders(command):
    """The folders of the command's -I, where a quoted or an angled include is looked for."""
    return [word[2:] for word in command if word.startswith('-I') and len(word) > 2]


def run(command, log):
    result = subprocess.run(command, capture_output=True, text=True, errors='replace')
    if result.returncode:
        log.write_text(result.stdout + result.stderr)
    return result.returncode == 0


def compile_game_unit(source, obj, deps, log, base):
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
        return (run([*compiler, *base, *listing(deps), '-emit-llvm', '-S', str(source), '-o', str(ir)], log)
                and run(['python3', str(config.PORT / 'build' / 'x86_float_casts.py'), str(ir), str(fixed)], log)
                and run(['clang', *base, *last_step(), '-c', '-x', 'ir', str(fixed), '-o', str(obj)], log))
    finally:
        ir.unlink(missing_ok=True)
        fixed.unlink(missing_ok=True)


def last_step():
    return ['-flto=thin'] if config.GAME_LTO else ['-Xclang', '-disable-llvm-passes']


def listing(deps):
    """The switches that make clang write the files it reads to `deps`, the system's too."""
    return ['-MD', '-MF', str(deps)]


def place(kept, obj):
    """Makes obj the kept object, by a link: they are never written in place."""
    if obj.exists():
        if obj.samefile(kept):
            return
        obj.unlink()
    os.link(kept, obj)


def compile_all(paths, kind):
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
    cache, tools = unit_cache.UnitCache(paths.out / 'units' / kind), tools_of(kind)
    bitcode = kind == 'game' and config.GAME_LTO

    def relative(source):
        return source.relative_to(root or units.host_root(paths, source))

    def name_of(source):
        return units.object_name(source, root or units.host_root(paths, source))

    def artifact_of(source):   # what the unit is compiled to: an object, or ThinLTO's bitcode
        name = name_of(source)
        return name[:-2] + '.bc' if bitcode else name

    # what a unit is known by: (command, searched folders, identity)
    def known_by(source):
        # Jet2's device layer is compiled with the generated renames
        command = [*base, *([] if kind == 'game' else calls_step.forced_header(paths, source))]
        return command, searched_folders(command), cache.identity(
            [*command, *(last_step() if kind == 'game' else [])], source, tools)

    def compile_one(source):
        command, search, identity = known_by(source)
        log = logs / (name_of(source)[:-2] + '.err')
        fresh, deps = cache.folder / f'{identity}.new.o', cache.folder / f'{identity}.new.d'
        if kind == 'game':
            ok = compile_game_unit(source, fresh, deps, log, command)
        else:
            ok = run(['clang++', *command, *listing(deps), '-c', str(source), '-o', str(fresh)], log)
        if not ok:
            return None
        kept = cache.store(identity, search, fresh, unit_cache.read_dependencies(deps.read_text()))
        deps.unlink()
        return kept

    kept = {}
    for source in sources:   # one after the other: this is Python's own work, which threads only slow down
        (logs / (name_of(source)[:-2] + '.err')).unlink(missing_ok=True)
        _, search, identity = known_by(source)
        kept[source] = cache.find(identity, search)
    compiled = [source for source in sources if not kept[source]]
    with ThreadPoolExecutor(paths.jobs) as pool:
        kept.update(zip(compiled, pool.map(compile_one, compiled)))
    objects = []
    for source in sources:
        obj = out / artifact_of(source)
        if kept[source]:
            place(kept[source], obj)
            objects.append(obj)
        else:
            obj.unlink(missing_ok=True)
    cache.prune()
    failed = {relative(source).as_posix(): logs / (name_of(source)[:-2] + '.err')
              for source in sources if not kept[source]}
    # An object of a source that is gone must not be linked.
    wanted = {artifact_of(source) for source in sources}
    for stale in [*out.glob('*.o'), *out.glob('*.bc'), *out.glob('*.key')]:
        if stale.name not in wanted:
            stale.unlink()
    print(f'{kind}: {len(objects)} of {len(sources)} units, {len(compiled)} compiled now')
    return objects, failed
