"""The program as an installable package, JSRF-Vita.vpk: the eboot, its shader bank, its param.sfo, and the pictures of
its bubble and LiveArea (config.livearea_of). None of the game's files, but the bank's programs are made from the game's
shaders, so a package is never committed."""
import shutil
import subprocess

# The bubble's name and the title ID, four letters and five digits. JSRF00001 was also this repository's first program,
# which installing this one replaces; JSRF00002, 4 and 5 were later ones.
TITLE, TITLE_ID, VERSION = 'Jet Set Radio Future', 'JSRF00001', '01.00'
FILE = 'JSRF-Vita.vpk'
BANK = 'bank.jet2gxm'   # in the package's root, which the program sees as app0: (gxm/bank_place.h)

# Large memory mode, +109 MiB of main memory (SDK reference, Development Environment guide, "Resource budgets"). It is
# headroom: a retail Vita gives a program 256 MiB without it, and the most the port has used is 193 MiB, 134 of them its
# own blocks (jet2::log_memory_use; 99th Street, and the same within 10 MiB elsewhere).
LARGE_MEMORY = 12


def make(sdk, eboot, bank, out, livearea):
    """Writes the package `out` from `eboot`, the shader bank and the pictures in the folder `livearea`, with the
    param.sfo made here in the folder package/ beside it."""
    parts = out.parent / 'package'
    parts.mkdir(exist_ok=True)
    pictures = [(path.relative_to(livearea).as_posix(), path) for path in sorted((livearea / 'sce_sys').rglob('*'))
                if path.is_file() and path.name != 'param.sfo']   # the package has its own
    sfo = parts / 'param.sfo'
    out.unlink(missing_ok=True)
    subprocess.run([sdk / 'bin' / 'vita-mksfoex', '-s', f'TITLE_ID={TITLE_ID}', '-s', f'APP_VER={VERSION}',
                    '-d', f'ATTRIBUTE2={LARGE_MEMORY}', TITLE, sfo], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sdk / 'bin' / 'vita-pack-vpk', '-s', sfo, '-b', eboot, '-a', f'{bank}={BANK}',
                    *[part for name, path in pictures for part in ('-a', f'{path}={name}')], out],
                   check=True, stdout=subprocess.DEVNULL)
    return out


def of_build(sdk, eboot, bank, livearea):
    """The package of a build, beside its eboot, and the bank there too: app0: is the eboot's folder when it runs by
    itself on a development kit. The program does not draw without its bank, so without one there is no package, and
    none of an earlier build stays. Returns the line for the log."""
    out, beside = eboot.with_name(FILE), eboot.with_name(BANK)
    if bank is None:
        for old in (out, beside):
            old.unlink(missing_ok=True)
        return f'{FILE} is not made: JET2_SHADER_BANK names no shader bank'
    shutil.copyfile(bank, beside)
    return str(make(sdk, eboot, beside, out, livearea))
