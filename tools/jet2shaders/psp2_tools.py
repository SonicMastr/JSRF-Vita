"""The PSP2 SDK's shader programs (psp2cgc, psp2shaderperf, psp2cgnm), the readers of their output, and the guard that
keeps what derives from the game out of the repository. build_bank.py and generate.py use them."""
import hashlib
import math
from pathlib import Path
import re
import subprocess
import xml.etree.ElementTree as ElementTree

# The one compiler the bank may be built with: psp2cgc of PSP2 SDK 3.5.0, build 13276. The Vita build has no psp2cgc,
# so the pin lives here; the compiler and its options are recorded per program in the manifest.
PINNED_COMPILER_VERSION = 'SDK 3.5.0 build 13276'
PINNED_COMPILER_SHA256 = 'dae6c92bb97b2b8adfa26a3f85589e80eacf4ba88d2d6189bff4eaa6c87a4e27'


class BankError(Exception):
    """A refusal or failure; its text is the message for the person running the builder."""


def fnv1a64(data):
    """FNV-1a 64: the hash that names a program's source (jet2/port/gxm/bank.h)."""
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


def path_inside_repository(path):
    """True when `path`, or an ancestor, is a checkout of the repository: it holds a .git (a folder, or the file of a
    linked worktree) or both AGENTS.md and jet2/port (a source archive). Symbolic links and '..' are resolved first;
    the part that does not exist yet is added back lexically."""
    path = Path(path)
    probe = path.absolute()
    missing = []
    while not probe.exists() and probe.parent != probe:
        missing.append(probe.name)
        probe = probe.parent
    resolved = probe.resolve()
    for part in reversed(missing):
        resolved = resolved / part
    for folder in [resolved] + list(resolved.parents):
        if (folder / '.git').exists() or ((folder / 'AGENTS.md').exists() and (folder / 'jet2' / 'port').is_dir()):
            return True
    return False


def require_outside_repository(path, what):
    if path_inside_repository(path):
        raise BankError('%s %s is inside the repository: shader banks and everything built from them derive from the '
                        'game and stay outside it (AGENTS rule 3)' % (what, path))


def write_text(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as stream:
        stream.write(text)


def check_compiler(path):
    """The SHA-256 of `path` when it is the pinned psp2cgc; BankError otherwise."""
    path = Path(path)
    if not path.is_file():
        raise BankError('psp2cgc not found: %s' % path)
    digest = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    found = digest.hexdigest()
    if found != PINNED_COMPILER_SHA256:
        raise BankError('%s is not the pinned compiler (psp2cgc %s): its SHA-256 is %s, the pin is %s'
                        % (path, PINNED_COMPILER_VERSION, found, PINNED_COMPILER_SHA256))
    return found


class CompileResult:
    def __init__(self, ok, log, gxp, sdb):
        self.ok = ok
        self.log = log
        self.gxp = gxp
        self.sdb = sdb


class PerfTimeout:
    """psp2shaderperf did not finish in time (it hangs on some programs)."""


class Tools:
    """The SDK programs as the builder uses them. Tests replace this class."""
    compiler_path = None

    def compiler_identity(self):
        return {'version': PINNED_COMPILER_VERSION, 'sha256': PINNED_COMPILER_SHA256}

    def compile(self, cwd, profile, level, options, timeout):
        raise NotImplementedError

    def shaderperf(self, gxp_path, timeout):
        raise NotImplementedError

    def cgnm(self, gxp_path):
        raise NotImplementedError


class SdkTools(Tools):
    def __init__(self, compiler=None, shaderperf=None, cgnm=None):
        self.compiler_path = Path(compiler) if compiler else None
        folder = self.compiler_path.parent if self.compiler_path else None
        self.shaderperf_path = Path(shaderperf) if shaderperf else (folder / 'psp2shaderperf.exe' if folder else None)
        self.cgnm_path = Path(cgnm) if cgnm else (folder / 'psp2cgnm.exe' if folder else None)

    def compiler_identity(self):
        if self.compiler_path is None:
            raise BankError('no psp2cgc given (--psp2cgc or JSRF_PSP2CGC)')
        return {'version': PINNED_COMPILER_VERSION, 'sha256': check_compiler(self.compiler_path)}

    def compile(self, cwd, profile, level, options, timeout):
        if self.compiler_path is None:
            raise BankError('no psp2cgc given (--psp2cgc or JSRF_PSP2CGC)')
        cwd = Path(cwd)
        # The relative names matter: psp2cgc folds the input's name as typed into the GXP's source GUID, so a fixed
        # name in the entry's own folder makes the bytes independent of where the work folder is.
        for stale in ('program.gxp', 'program.sdb.xml'):
            (cwd / stale).unlink(missing_ok=True)
        command = [str(self.compiler_path)] + list(options) + ['-nocolor', '-profile', profile, '-o', 'program.gxp',
                                                              '-xmlsdb', 'program.sdb.xml', 'program.cg']
        try:
            result = subprocess.run(command, cwd=str(cwd), capture_output=True, text=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            return CompileResult(False, 'psp2cgc timed out after %d s' % timeout, None, None)
        log = (result.stdout + result.stderr).strip()
        gxp_path, sdb_path = cwd / 'program.gxp', cwd / 'program.sdb.xml'
        if result.returncode != 0 or not gxp_path.is_file() or gxp_path.stat().st_size == 0:
            return CompileResult(False, log or 'psp2cgc exit %d' % result.returncode, None, None)
        sdb = sdb_path.read_text(encoding='utf-8') if sdb_path.is_file() else None
        return CompileResult(True, log, gxp_path.read_bytes(), sdb)

    def shaderperf(self, gxp_path, timeout):
        if self.shaderperf_path is None:
            raise BankError('no psp2shaderperf given')
        try:
            result = subprocess.run([str(self.shaderperf_path), '-disasm', str(gxp_path)], capture_output=True,
                                    text=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            return PerfTimeout()
        if result.returncode != 0:
            raise BankError('psp2shaderperf failed on %s (exit %d): %s' % (gxp_path, result.returncode,
                                                                          (result.stderr or result.stdout).strip()))
        return result.stdout

    def cgnm(self, gxp_path):
        if self.cgnm_path is None:
            raise BankError('no psp2cgnm given')
        result = subprocess.run([str(self.cgnm_path), str(gxp_path)], capture_output=True, text=True)
        if result.returncode != 0:
            raise BankError('psp2cgnm failed on %s (exit %d): %s' % (gxp_path, result.returncode,
                                                                    (result.stderr or result.stdout).strip()))
        return result.stdout


def _sdb_root(text):
    try:
        return ElementTree.fromstring(text.encode('utf-8') if isinstance(text, str) else text)
    except ElementTree.ParseError as error:
        raise BankError('the SDB is not valid XML: %s' % error)


def _sdb_children(root, parent, child):
    results = []
    for element in root.iter():
        if element.tag.split('}')[-1] == parent:
            results += [c for c in element if c.tag.split('}')[-1] == child]
    return results


def sdb_varyings(text):
    return [e.get('semantic') for e in _sdb_children(_sdb_root(text), 'resourceInfo', 'varying')]


def check_texcoord_contiguity(text):
    """The TEXCOORD outputs of a vertex program are one contiguous range from TEXCOORD0 (spec M17-D9), so fragment
    programs are patched without a vertex program. Returns how many there are."""
    numbers = sorted(int(m.group(1)) for s in sdb_varyings(text) for m in [re.fullmatch(r'texcoord(\d+)', s or '')] if m)
    if numbers != list(range(len(numbers))):
        raise BankError('TEXCOORD outputs %s are not one contiguous range from TEXCOORD0'
                        % ', '.join('TEXCOORD%d' % n for n in numbers))
    return len(numbers)


def parse_shaderperf(text):
    summary = re.search(r'Total estimated cost:\s*([\d.]+)\s*cycles,\s*([A-Za-z-]+)\s*mode', text)
    registers = re.search(r'Register count:\s*(\d+)\s*PAs,\s*(\d+)\s*temps,\s*(\d+)\s*SAs', text)
    if not summary or not registers:
        raise BankError('psp2shaderperf output has no cost or register line: %s' % text.strip()[:120])
    perf = {'cycles': float(summary.group(1)), 'mode': summary.group(2).lower(), 'pas': int(registers.group(1)),
            'temps': int(registers.group(2)), 'sas': int(registers.group(3)), 'branches': 0, 'lda': 0}
    section = None
    warnings = []
    for line in text.splitlines():
        stripped = line.strip()
        if stripped in ('Primary program:', 'Secondary program:'):
            section = stripped
            continue
        if stripped.startswith('High level analysis:'):
            section = 'analysis'
            continue
        if section == 'analysis':
            if stripped.startswith('- '):
                warnings.append(stripped[2:])
            continue
        # " 3 : !p0 br              #4", "#4 : !p0 br ...", " 33:     +rcp.f32 ..."
        match = re.match(r'^\s*#?\d+\s*:\s*\+?\s*(?:!?p\d\s+)?([a-z][a-z0-9_.]*)\b', line)
        if match and section == 'Primary program:':
            mnemonic = match.group(1)
            if mnemonic == 'br':
                perf['branches'] += 1
            elif mnemonic.startswith('lda'):
                perf['lda'] += 1
    perf['warnings'] = warnings
    reads = re.search(r'Texture reads:\s*(\d+)\s*non-dependent,\s*dependent:\s*(\d+)\s*unconditional,\s*(\d+)\s*conditional', text)
    if reads:
        perf['texture_reads'] = {'non_dependent': int(reads.group(1)), 'dependent_unconditional': int(reads.group(2)),
                                 'dependent_conditional': int(reads.group(3))}
    return perf


def parse_cgnm(text):
    parsed = {'attrs': [], 'unibufs': {}, 'unis': []}
    for line in text.splitlines():
        parts = line.split()
        if not parts or parts[0].startswith('#'):
            continue
        if parts[0] == 'attr' and len(parts) == 5:
            parsed['attrs'].append((parts[1], parts[2], parts[3], int(parts[4])))
        elif parts[0] == 'unibuf' and len(parts) == 3:
            parsed['unibufs'][int(parts[1])] = int(parts[2])
        elif parts[0] == 'uni' and len(parts) == 6:
            parsed['unis'].append((parts[1], parts[2], int(parts[3]), int(parts[4]), parts[5]))
    return parsed


def percentile(values, fraction):
    """Nearest rank."""
    ordered = sorted(values)
    return ordered[max(0, math.ceil(fraction * len(ordered)) - 1)]
