"""The link attempt. Aliases for the folded functions, then the link; whatever is left undefined goes to
undefined.txt. Nothing is stubbed."""
import collections
import re
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor

import aliases
import config
import layout
import package
import report

SDK_LIBRARIES = ['SDL3', 'SceGxm_stub', 'SceDisplay_stub', 'SceCtrl_stub', 'SceTouch_stub', 'SceAudio_stub',
                 'SceAudioIn_stub', 'SceKernelDmacMgr_stub', 'SceAppMgr_stub', 'SceCommonDialog_stub',
                 'SceSysmodule_stub', 'SceMotion_stub', 'SceHid_stub', 'SceIme_stub', 'ScePower_stub',
                 'SceRazorCapture_stub_weak', 'SceRazorHud_stub_weak', 'ScePerf_stub_weak',
                 'SceProcessmgr_stub', 'SceAppUtil_stub', 'SceCamera_stub', 'SceNet_stub', 'SceNetCtl_stub', 'm']
# Game objects call these by the C library's names, but the library's wchar_t is 32 bits and the game's 16: rename
# them, so that they show up as undefined instead of silently linking to the wrong function.
WIDE_FUNCTIONS = ['wcslen', 'wcscpy', 'wcsncpy', 'wcscat', 'wcscmp', 'wcsncmp', 'wcsstr', 'wcschr', 'wcsrchr',
                  '_wcsicmp', 'swprintf', 'vswprintf', '_snwprintf', 'wcstol', 'wcstoul']

# The functions whose calls go to a __wrap_ function of the program: the heap is host/crt.cpp's, as in Jet2's link, and
# the pthread library's wait is platform/src/vita/pthread_wait_vita.cpp's.
WRAPPED = ('malloc', 'free', 'calloc', 'realloc', 'pte_osSemaphoreCancellablePend')


# The game's calls that go to an adapter of the port's (host/abi.cpp): the two sides lay their arguments out
# differently. build/abi_check.py finds them.
ABI_ADAPTERS = ['SetFilePointerEx']


def run(command):
    return subprocess.run([str(c) for c in command], capture_output=True, text=True, errors='replace')


def check(command):
    result = run(command)
    if result.returncode:
        raise SystemExit(f'link: {command[0]} failed:\n{result.stderr[-3000:]}')
    return result.stdout


def prepare_game_objects(paths, objects):
    """Copies of the game's objects with the 16-bit wide-string calls renamed (the originals stay as compiled)."""
    out = paths.link / 'game'
    out.mkdir(exist_ok=True)
    redefine = [f'--redefine-sym={name}=jet2_{name}' for name in WIDE_FUNCTIONS]
    redefine += [f'--redefine-sym={name}=jet2_game_{name}' for name in ABI_ADAPTERS]
    # the game's constructors are run by host/platform_main.cpp, after the paths are set up
    redefine.append('--rename-section=.init_array=jet2_ctors')
    copies = [out / obj.name for obj in objects]
    stamp = out / 'objcopy.txt'   # the switches the copies there were made with
    same = stamp.is_file() and stamp.read_text() == '\n'.join(redefine)

    def copy_one(obj, copy):
        # a copy is as old as its object, so one that is not is of another version (thinlto.py keeps unchanged ones)
        if not (same and copy.is_file() and copy.stat().st_mtime_ns == obj.stat().st_mtime_ns):
            check([paths.tool('objcopy'), *redefine, obj, copy])
            shutil.copystat(obj, copy)

    stamp.unlink(missing_ok=True)
    with ThreadPoolExecutor(paths.jobs) as pool:
        list(pool.map(copy_one, objects, copies))
    stamp.write_text('\n'.join(redefine))
    wanted = {obj.name for obj in objects}
    for stale in out.glob('*.o'):
        if stale.name not in wanted:
            stale.unlink()
    return copies


def prepare_host_objects(paths, objects):
    """Jet2's host objects with their static constructors moved out of .init_array, as the game's: some read the
    environment, create folders and write the log (host/inputlog.cpp's InputLogInit opens jsrf.log), which is wrong
    before the port has set its folders. The platform's and the port's objects stay as they are."""
    out = paths.link / 'host'
    out.mkdir(exist_ok=True)
    copies = []
    for obj in objects:
        if obj.parent.name != 'host':
            copies.append(obj)
            continue
        copy = out / obj.name
        check([paths.tool('objcopy'), '--rename-section=.init_array=jet2_host_ctors', obj, copy])
        copies.append(copy)
    return copies


def commons(paths):
    """CRI's commons (Jet2's CRI/data_00269A40.asm) at the x86 sizes."""
    source = paths.link / 'cri_commons.S'
    check(['python3', config.PORT / 'build' / 'commons.py', paths.source / 'CRI' / 'data_00269A40.asm', source])
    obj = paths.link / 'cri_commons.o'
    check([paths.tool('gcc'), '-c', source, '-o', obj])
    return obj


def symbols(paths, objects):
    """({object name: set of undefined names}, set of defined global names) by nm."""
    undefined, defined = collections.defaultdict(set), set()
    current = None
    for line in check([paths.tool('nm'), '-g', *objects]).splitlines():
        if line.endswith(':'):
            current = line[:-1].rsplit('/', 1)[-1]
            continue
        parts = line.split()
        if len(parts) == 2 and parts[0] in 'Uw':
            if parts[0] == 'U':
                undefined[current].add(parts[1])
        elif len(parts) == 3:
            defined.add(parts[2])
    return undefined, defined


def demangle(paths, names):
    names = sorted(names)
    result = subprocess.run([paths.tool('c++filt')], input='\n'.join(names), capture_output=True, text=True, check=True)
    return dict(zip(names, result.stdout.splitlines()))


def alias_script(paths, objects):
    """Linker script of PROVIDE()s: the folded functions (aliases.py's naming) and the complete-object
    constructors and destructors that only the base-object form was emitted for (Jet2's C1/C2 rule)."""
    nm, filt = paths.tool('nm'), paths.tool('c++filt')
    undefined, defined = aliases.symbols(nm, filt, [str(o) for o in objects])
    listing = (paths.source / 'JSRF' / 'aliases.asm').read_text(encoding='latin-1')
    lines, unresolved = [], []
    for alias, target in re.findall(r'^ALIAS\s*<([^>]+)>\s*=\s*<([^>]+)>', listing, re.M):
        name, target_name = aliases.qualified(alias), aliases.qualified(target)
        if name.startswith(aliases.NOT_THE_GAMES) or name in aliases.NEEDS_A_FUNCTION or name not in undefined:
            continue
        targets = defined.get(target_name, [])
        if len(targets) != 1:
            unresolved.append(f'{name} -> {target_name}: {len(targets)} definitions')
            continue
        lines += [f'PROVIDE({symbol} = {targets[0]});   /* {name} is {target_name} */' for symbol in undefined[name]]
    all_undefined = {s for group in undefined.values() for s in group}
    all_defined = {s for group in defined.values() for s in group}
    for symbol in sorted(all_undefined):
        other = symbol.replace('C1E', 'C2E').replace('D1E', 'D2E')
        if other != symbol and other in all_defined:
            lines.append(f'PROVIDE({symbol} = {other});   /* the complete-object form is the base-object one */')
    lines += long_aliases(paths, all_undefined, all_defined, lines)
    script = paths.link / 'aliases.ld'
    script.write_text('/* Written by jet2/port/build/link.py */\n' + ''.join(f'{line}\n' for line in lines))
    print(f'aliases: {len(lines)} written; {len(unresolved)} of JSRF/aliases.asm could not be bound')
    for line in unresolved:
        print(f'  {line}')
    return script


def long_aliases(paths, undefined, defined, already):
    """On this target DWORD (unsigned long) and unsigned int are the same 4 bytes, but C++ names tell them apart, and the
    game declares some functions with the one and defines them with the other (Jet2's 64-bit targets have
    `#define long int`). Binds such a name to the definition that differs only in long against int."""
    bound = {re.match(r'PROVIDE\((\S+) =', line).group(1) for line in already}
    missing = sorted(s for s in undefined - defined - bound if s.startswith('_Z'))
    if not missing:
        return []

    def as_int(name):
        return re.sub(r'\blong\b(?! long)', 'int', name.replace('long long', 'LL'))

    candidates = collections.defaultdict(set)
    for symbol, name in demangle(paths, [s for s in defined if s.startswith('_Z')]).items():
        candidates[as_int(name)].add(symbol)
    lines = []
    for symbol, name in demangle(paths, missing).items():
        found = candidates.get(as_int(name), set())
        if len(found) == 1:
            lines.append(f'PROVIDE({symbol} = {next(iter(found))});   /* {name}: long against int */')
    return lines


def duplicates(paths, objects):
    """Strong names defined twice: the link takes the first (--allow-multiple-definition), so they are written down."""
    owners = collections.defaultdict(list)
    for line in check([paths.tool('nm'), '-A', '-g', '--defined-only', *objects]).splitlines():
        parts = line.rsplit(None, 2)
        if len(parts) == 3 and parts[1] in ('T', 'D', 'B', 'R'):
            owners[parts[2]].append(parts[0].split(':')[0].rsplit('/', 1)[-1])
    twice = {symbol: names for symbol, names in owners.items() if len(names) > 1}
    named = demangle(paths, twice)
    (paths.out / 'duplicates.txt').write_text(''.join(f'{named[s]}: {" ".join(twice[s])}\n' for s in sorted(twice)))
    return len(twice)


def eboot(paths, elf):
    """The program as the Vita loads it, in the output folder."""
    velf, out = paths.link / 'jet2.velf', paths.out / 'eboot.bin'
    out.unlink(missing_ok=True)
    check([paths.sdk / 'bin' / 'vita-elf-create', elf, velf])
    check([paths.sdk / 'bin' / 'vita-make-fself', '-c', velf, out])
    shutil.copy2(elf, paths.out / 'jet2.elf')   # beside the eboot, unstripped: addresses in a run's log are looked up in it
    return out


def attempt(build, paths, game_objects, host_objects):
    game = prepare_game_objects(paths, game_objects) + [commons(paths)]
    host_objects = prepare_host_objects(paths, host_objects)
    objects = game + host_objects
    script = alias_script(paths, objects)
    print(f'duplicates: {duplicates(paths, host_objects + game)} strong names defined more than once (duplicates.txt)')
    elf = paths.link / 'jet2.elf'
    elf.unlink(missing_ok=True)
    response = paths.link / 'objects.rsp'
    response.write_text(''.join(f'"{o}"\n' for o in host_objects + game))
    command = [paths.tool('g++'), '-Wl,-q', '-Wl,-z,max-page-size=0x10000', '-Wl,--no-wchar-size-warning',
               '-Wl,--no-enum-size-warning', '-Wl,--no-warn-execstack', '-Wl,--no-demangle',
               # as Jet2's link: the program's malloc and free are host/crt.cpp's. The first definition of a name is the
               # one linked (the host's objects come first): duplicates.txt. The device layer's entries do not rely on
               # it: their names are defined once, by jet2/port/calls, and calls_step.check finds a missed rename
               '-Wl,--allow-multiple-definition', *[f'-Wl,--wrap={n}' for n in WRAPPED],
               *layout.link_flags(paths.link),
               '-o', elf, f'@{response}', script,
               '-Wl,--start-group', *[f'-l{n}' for n in SDK_LIBRARIES], '-lstdc++', '-Wl,--end-group',
               '-Wl,--whole-archive', '-lpthread', '-Wl,--no-whole-archive']
    result = run(command)
    (paths.link / 'link.log').write_text(result.stderr)
    needed = set(re.findall(r"undefined reference to `([^']+)'", result.stderr))
    other = [line for line in result.stderr.splitlines()
             if 'undefined reference' not in line and re.search(r'error|cannot|multiple definition|relocation', line, re.I)]
    for line in other[:15]:
        print(f'  ld: {line}')
    undefined, _ = symbols(paths, objects)
    needers = {name: sorted(o for o, names in undefined.items() if name in names) for name in needed}
    totals = report.undefined_report(paths, needers, demangle(paths, needed))
    if result.returncode == 0:
        print(f'link: succeeded, {elf}')
        program = eboot(paths, elf)
        print(f'eboot: {program}')
        print(f'package: {package.of_build(paths.sdk, program, paths.shader_bank, paths.livearea)}')
        return 0
    print(f'link: failed, {len(needed)} undefined names (see {paths.out / "undefined.txt"})')
    for subsystem, count in sorted(totals.items(), key=lambda i: -i[1]):
        print(f'  {count:5} {subsystem}')
    return 2
