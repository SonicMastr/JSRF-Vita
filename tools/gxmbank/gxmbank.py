#!/usr/bin/env python3
"""The M17 shader bank builder (spec M17-D10, D11; plan Task 24). Never commit its output.

The renderer asks the offline bank for a program by key (rhi::gxm::m17::program_keys.h). This tool builds that bank:

  collect   merge identity folders (--gxm-identities, host_common/gxm_identities.h), the device's miss files
            (--misses, libs/rhi/src/gxm/m17/miss_policy.h) and the XBE's NV2A programs
  emit      write each key's Cg with the current emitters (gxm_emit_tool, tools/gxmbank/emit_tool.cpp)
  compile   psp2cgc, one program per folder, at the level the family needs (fallback recorded)
  verify    GXP and SDB checks, psp2cgnm reflection against the CPU layout, psp2shaderperf cost and branch checks
  pack      write the bank file (rhi::gxm::m17 bank_format.h) and a manifest beside it
  check     read the bank back, compare it with the manifest, and open it with the C++ BankView
  report    entries per family, optimization levels, cycle percentiles, bytes
  build     all of the above in order

Everything that shapes a program is C++: the key encoding, the emitters and the build identity the device checks the
bank against. The identity in the bank header is read from gxm_emit_tool (compiled against the same generated
gxm_build_identity.h as the Vita binary), never recomputed here.

Game data (AGENTS rule 3): identity folders, the XBE, the work folder and the bank all derive from the game, so every
input and output inside a checkout of the repository is refused.
"""
import argparse
import concurrent.futures
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ElementTree

# The one compiler the bank may be built with (spec M17-D10): psp2cgc of PSP2 SDK 3.5.0, build 13276. The Vita build
# has no psp2cgc, so the pin lives here; the compiler and its options are recorded per program in the manifest.
PINNED_COMPILER_VERSION = 'SDK 3.5.0 build 13276'
PINNED_COMPILER_SHA256 = 'dae6c92bb97b2b8adfa26a3f85589e80eacf4ba88d2d6189bff4eaa6c87a4e27'

MANIFEST_SCHEMA = 1
BANK_MAGIC = b'JSRFGXMB'
BANK_HEADER_BYTES = 128
BANK_ENTRY_BYTES = 24
BANK_ALIGNMENT = 16
SYNTHETIC_COUNT = 5
IDENTITY_FORMAT_LINE = 'jsrf-gxm-identity 1'
FAMILIES = ('nv2a-vertex', 'fixed-vertex', 'combiner', 'stage')   # Family enum order (program_keys.h)
VERTEX_UNIFORMS_BYTES = 352                                        # sizeof(rhi::VertexUniforms)
NV2A_DEFAULT_UNIFORMS = ('nv_special', 'nv_target', 'nv_texture_scale01', 'nv_texture_scale23')
SA_LIMIT = 128                                                     # secondary attributes (spec M17-D6)

# What the pinned compiler writes into a GXP. Observed on every program of the four PC routes' identity sets (56
# programs) and the synthetic programs; sceGxmProgramCheck on the device is the authority (plan Task 31).
GXP_MAGIC = b'GXP\0'
GXP_VERSION_BYTES = bytes.fromhex('01055003')    # bytes 4-7: format 1.5, SDK 3.50
GXP_HEADER_MIN = 0x40
GXP_SIZE_OFFSET = 8                              # the size without the padding that rounds the file up to 4 bytes
GXP_TYPE_OFFSET = 0x16                           # bit 0: 1 vertex program (byte 0x19), 0 fragment program (0x18)


class BankError(Exception):
    """A refusal or failure; its text is the message for the person running the builder."""


# ---------------------------------------------------------------------------------------------------------------
# Small utilities

def fnv1a64(data):
    """FNV-1a 64 (program_keys.h hash_bytes): the bank table's hash and the identity files' names."""
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


def path_inside_repository(path):
    """True when `path`, or an ancestor, is a checkout of the repository: it holds a .git (a folder, or the file of a
    linked worktree) or both AGENTS.md and CMakePresets.json (a source archive). Symbolic links and '..' are resolved
    first; the part that does not exist yet is added back lexically (host_common path_is_inside_repository)."""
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
        if (folder / '.git').exists() or ((folder / 'AGENTS.md').exists() and (folder / 'CMakePresets.json').exists()):
            return True
    return False


def require_outside_repository(path, what):
    if path_inside_repository(path):
        raise BankError('%s %s is inside the repository: identities, banks and everything built from them derive from '
                        'the game and stay outside it (AGENTS rule 3)' % (what, path))


def write_text(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as stream:
        stream.write(text)


def write_atomic(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + '.tmp')
    temporary.write_bytes(data)
    os.replace(temporary, path)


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


# ---------------------------------------------------------------------------------------------------------------
# Identity files (host_common/gxm_identities.h, version 1)

class IdentityFile:
    def __init__(self, family, key, state, fast_vertex_lowering, levers, description):
        self.family = family
        self.key = key
        self.state = state
        self.fast_vertex_lowering = fast_vertex_lowering
        self.levers = levers
        self.description = description


def parse_identity_file(text, name='identity file'):
    lines = text.replace('\r\n', '\n').split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    if not lines or lines[0] != IDENTITY_FORMAT_LINE:
        raise BankError('%s: not an identity file of format 1 (first line "%s")' % (name, lines[0] if lines else ''))
    wanted = ['family', 'key', 'state', 'fast-vertex-lowering', 'levers', 'description']
    fields = {}
    if len(lines) != 1 + len(wanted):
        raise BankError('%s: expected %d field lines, found %d' % (name, len(wanted), len(lines) - 1))
    for expected, line in zip(wanted, lines[1:]):
        label, separator, value = line.partition(':')
        if label != expected or not separator:
            raise BankError('%s: field "%s" expected where "%s" stands' % (name, expected, line[:40]))
        fields[expected] = value.strip()
    if fields['family'] not in FAMILIES:
        raise BankError('%s: unknown family "%s"' % (name, fields['family']))
    if fields['state'] not in ('normal', 'compat', 'both'):
        raise BankError('%s: unknown state "%s"' % (name, fields['state']))
    if fields['fast-vertex-lowering'] not in ('0', '1'):
        raise BankError('%s: fast-vertex-lowering must be 0 or 1' % name)
    if not re.fullmatch(r'(?:[0-9a-fA-F]{2})+', fields['key']):
        raise BankError('%s: the key is not hex' % name)
    key = bytes.fromhex(fields['key'])
    if FAMILIES[key[0]] != fields['family'] if key[0] < len(FAMILIES) else True:
        raise BankError('%s: the key bytes name another family than "%s"' % (name, fields['family']))
    return IdentityFile(fields['family'], key, fields['state'], int(fields['fast-vertex-lowering']),
                        fields['levers'], fields['description'])


def parse_miss_file(text, name):
    """The device's miss file (spec M17-D11, miss_policy.h): one "vertex <hex>" or "fragment <hex>" line per missed key,
    the hex being the key's canonical bytes, the same as an identity file's `key:` line. Returns (line number, key)
    pairs. A line that is not that, or whose kind disagrees with the key's family, stops the build naming the line."""
    keys = []
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        where = '%s:%d' % (name, number)
        kind, _, hex_text = line.partition(' ')
        hex_text = hex_text.strip()
        if kind not in ('vertex', 'fragment') or not hex_text:
            raise BankError('%s: expected "vertex <hex>" or "fragment <hex>", found "%s"' % (where, line[:60]))
        try:
            key = bytes.fromhex(hex_text)
        except ValueError:
            raise BankError('%s: the key is not hexadecimal: "%s"' % (where, hex_text[:60]))
        try:
            family = family_of_key(key)
        except BankError as error:
            raise BankError('%s: %s' % (where, error))
        is_vertex = family in ('nv2a-vertex', 'fixed-vertex')
        if is_vertex != (kind == 'vertex'):
            raise BankError('%s: a %s line holds a %s key (%s)' % (where, kind, 'vertex' if is_vertex else 'fragment', family))
        keys.append((number, key))
    return keys


def family_of_key(key):
    if not key or key[0] >= len(FAMILIES):
        raise BankError('key %s does not start with a family byte' % key.hex()[:20])
    return FAMILIES[key[0]]


# ---------------------------------------------------------------------------------------------------------------
# Tools: the C++ emitter and the SDK programs. Tests replace this class.

class CompileResult:
    def __init__(self, ok, log, gxp, sdb):
        self.ok = ok
        self.log = log
        self.gxp = gxp
        self.sdb = sdb


class PerfTimeout:
    """psp2shaderperf did not finish in time (it hangs on the strict NV2A programs)."""


class Tools:
    """The interface the builder uses. Subclasses fill in the processes."""
    compiler_path = None

    def identity(self):
        raise NotImplementedError

    def synthetic_list(self):
        raise NotImplementedError

    def repository_root(self):
        return Path(__file__).resolve().parents[2]

    def emit(self, key_hex, out_path):
        raise NotImplementedError

    def describe(self, key_hex):
        raise NotImplementedError

    def scan_xbe(self, xbe, out_path, lowering):
        raise NotImplementedError

    def check_bank(self, bank, keys_file):
        raise NotImplementedError

    def compiler_identity(self):
        return {'version': PINNED_COMPILER_VERSION, 'sha256': PINNED_COMPILER_SHA256}

    def compile(self, cwd, key_hex, profile, level, options, timeout):
        raise NotImplementedError

    def shaderperf(self, gxp_path, timeout):
        raise NotImplementedError

    def cgnm(self, gxp_path):
        raise NotImplementedError


class SdkTools(Tools):
    def __init__(self, emit_tool, compiler=None, shaderperf=None, cgnm=None):
        self.emit_tool = Path(emit_tool)
        self.compiler_path = Path(compiler) if compiler else None
        folder = self.compiler_path.parent if self.compiler_path else None
        self.shaderperf_path = Path(shaderperf) if shaderperf else (folder / 'psp2shaderperf.exe' if folder else None)
        self.cgnm_path = Path(cgnm) if cgnm else (folder / 'psp2cgnm.exe' if folder else None)

    # -- the C++ emitter --
    def _run_emit_tool(self, *args):
        try:
            result = subprocess.run([str(self.emit_tool)] + [str(a) for a in args], capture_output=True, text=True)
        except OSError as error:
            raise BankError('cannot run %s: %s' % (self.emit_tool, error))
        if result.returncode != 0:
            raise BankError('gxm_emit_tool %s failed (exit %d): %s'
                            % (' '.join(str(a) for a in args[:1]), result.returncode,
                               (result.stderr or result.stdout).strip()))
        return result.stdout

    @staticmethod
    def _pairs(text):
        found = {}
        for line in text.splitlines():
            parts = line.split()
            if len(parts) >= 2:
                found[parts[0]] = parts[1]
        return found

    def identity(self):
        values = self._pairs(self._run_emit_tool('--identity'))
        try:
            return {'emitter_sha256': values['emitter-sha256'], 'format': int(values['format']),
                    'fast_vertex_lowering': int(values['fast-vertex-lowering']),
                    'cg_options_mask': int(values['cg-options-mask'])}
        except (KeyError, ValueError) as error:
            raise BankError('gxm_emit_tool --identity printed an unexpected line: %s' % error)

    def synthetic_list(self):
        listed = [tuple(line.split()) for line in self._run_emit_tool('--synthetic-list').splitlines() if line.strip()]
        if len(listed) != SYNTHETIC_COUNT or any(len(item) != 3 for item in listed):
            raise BankError('gxm_emit_tool --synthetic-list did not list %d programs' % SYNTHETIC_COUNT)
        return listed

    def emit(self, key_hex, out_path):
        return self._pairs(self._run_emit_tool('--emit', key_hex, out_path))

    def describe(self, key_hex):
        info = {'uniforms': [], 'attributes_read': None, 'block_bytes': None}
        for line in self._run_emit_tool('--describe', key_hex).splitlines():
            parts = line.split()
            if not parts:
                continue
            if parts[0] == 'family':
                info['family'] = parts[1]
            elif parts[0] == 'profile':
                info['profile'] = parts[1]
            elif parts[0] == 'uniform' and len(parts) == 4:
                info['uniforms'].append((parts[1], int(parts[2]), int(parts[3])))
            elif parts[0] == 'attributes-read':
                info['attributes_read'] = int(parts[1])
            elif parts[0] == 'block-bytes':
                info['block_bytes'] = int(parts[1])
        return info

    def scan_xbe(self, xbe, out_path, lowering):
        values = self._pairs(self._run_emit_tool('--scan-xbe', xbe, out_path, '--lowering', lowering))
        return {key: int(value) for key, value in values.items()}

    def check_bank(self, bank, keys_file):
        return self._pairs(self._run_emit_tool('--check-bank', bank, keys_file))

    # -- the SDK --
    def compiler_identity(self):
        if self.compiler_path is None:
            raise BankError('no psp2cgc given (--psp2cgc or JSRF_PSP2CGC)')
        return {'version': PINNED_COMPILER_VERSION, 'sha256': check_compiler(self.compiler_path)}

    def compile(self, cwd, key_hex, profile, level, options, timeout):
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


# ---------------------------------------------------------------------------------------------------------------
# Checks of a compiled program

def check_gxp(data, profile):
    """The structural checks that do not need the device: the GXP header the pinned compiler writes, the size field
    against the file, and the program type against the profile. sceGxmProgramCheck on the device stays the authority."""
    if len(data) < GXP_HEADER_MIN:
        raise BankError('GXP too short: %d bytes' % len(data))
    if data[:4] != GXP_MAGIC:
        raise BankError('GXP magic is %r, not %r' % (data[:4], GXP_MAGIC))
    if data[4:8] != GXP_VERSION_BYTES:
        raise BankError('GXP version bytes are %s, the pinned compiler writes %s'
                        % (data[4:8].hex(), GXP_VERSION_BYTES.hex()))
    size = struct.unpack_from('<I', data, GXP_SIZE_OFFSET)[0]
    if not (size <= len(data) <= size + 3) or len(data) % 4:
        raise BankError('GXP size field is %d but the file is %d bytes (the file must be the size rounded up to 4)'
                        % (size, len(data)))
    is_vertex = bool(data[GXP_TYPE_OFFSET] & 1)
    if is_vertex != (profile == 'sce_vp_psp2'):
        raise BankError('GXP program type is %s, the profile %s' % ('vertex' if is_vertex else 'fragment', profile))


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


def check_sdb_options(text, profile, level, options):
    """The compile options the SDB records equal the ones the manifest says the program was built with."""
    recorded = {e.get('name'): e.get('value') for e in _sdb_children(_sdb_root(text), 'compileOptions', 'option')}
    expected = {'profile': profile, 'optimizationlevel': str(level),
                'fastmath': 'false' if '-nofastmath' in options else 'true',
                'fastprecision': 'true' if '-fastprecision' in options else 'false',
                'warningsaserrors': 'true' if '-Werror' in options else 'false'}
    for name, value in expected.items():
        if recorded.get(name) != value:
            raise BankError('SDB option %s is %s, expected %s' % (name, recorded.get(name), value))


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


# -- psp2shaderperf --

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


def count_cg_branches(cg):
    """Data-dependent control flow in the Cg source (comments removed): the stand-in for a disassembly scan of a
    program psp2shaderperf cannot analyse."""
    stripped = re.sub(r'//[^\n]*', '', re.sub(r'/\*.*?\*/', '', cg, flags=re.S))
    return len(re.findall(r'\bif\s*\(|\bwhile\s*\(|\bfor\s*\(|\?', stripped))


# -- psp2cgnm reflection --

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


def _check_uniform_offsets(parsed, described, label):
    """Every uniform of buffer 0 is one the CPU layout names, at the byte offset the CPU writes it (psp2cgnm gives the
    resource in 32-bit words). A described field the compiler dropped is a field the program does not read."""
    layout = {name: offset for name, offset, _ in described}
    count = 0
    for name, _, _, resource, container in parsed['unis']:
        if container != '0':
            raise BankError('%s: uniform %s is in container %s; the program has no default uniforms' % (label, name, container))
        if name not in layout:
            raise BankError('%s: reflected uniform %s is not in the CPU layout' % (label, name))
        if resource * 4 != layout[name]:
            raise BankError('%s: uniform %s is at byte %d, the CPU layout writes it at %d'
                            % (label, name, resource * 4, layout[name]))
        count += 1
    return count


def check_fragment_reflection(described, text):
    parsed = parse_cgnm(text)
    count = _check_uniform_offsets(parsed, described['uniforms'], 'fragment reflection')
    block = described.get('block_bytes')
    size = parsed['unibufs'].get(0, 0)
    if block is not None and size > block:
        raise BankError('fragment reflection: unibuf is %d bytes, the CPU block is %d' % (size, block))
    return {'uniforms': count, 'unibuf': size}


def check_fixed_reflection(described, text):
    parsed = parse_cgnm(text)
    count = _check_uniform_offsets(parsed, described['uniforms'], 'fixed-function reflection')
    if parsed['unibufs'].get(0, 0) > VERTEX_UNIFORMS_BYTES:
        raise BankError('fixed-function reflection: unibuf is larger than the %d-byte VertexUniforms' % VERTEX_UNIFORMS_BYTES)
    mask = described.get('attributes_read')
    reflected = []
    for name, semantic, _, resource in parsed['attrs']:
        match = re.fullmatch(r'ATTR(\d+)', semantic)
        if not match:
            raise BankError('fixed-function reflection: attribute %s has semantic %s' % (name, semantic))
        reflected.append((int(match.group(1)), resource))
    reflected.sort()
    for index, (slot, resource) in enumerate(reflected):
        # psp2cgc numbers the attributes it keeps consecutively, 4 words a float4, in declaration (slot) order.
        if resource != 4 * index:
            raise BankError('fixed-function reflection: attribute ATTR%d is at register %d, expected %d'
                            % (slot, resource, 4 * index))
    if mask is not None and sum(1 << slot for slot, _ in reflected) != mask:
        raise BankError('fixed-function reflection: attribute set %s differs from the emitter\'s mask %#x'
                        % (['ATTR%d' % s for s, _ in reflected], mask))
    return {'uniforms': count, 'attributes': len(reflected)}


def check_nv2a_reflection(cg, text):
    """NV2A vertex program: constants in the buffer's declaration order (VertexDrawData::constants(), ascending
    slots) or the relative-addressed array: 192 entries, or 194 for a bounded program, whose buffer has a zero row
    before and after the registers (UniformPlanner::nv2a_constants); inputs ATTR<n> for the registers the program
    declares; default uniforms only the four per-draw scalars (nv2a_vertex_cg.h)."""
    parsed = parse_cgnm(text)
    slots = [int(m.group(1)) for m in re.finditer(r'uniform\s+float4\s+nv_constant_(\d+)\s*:\s*BUFFER\[0\]', cg)]
    array = re.search(r'uniform\s+float4\s+nv_constants\[(192|194)\]\s*:\s*BUFFER\[0\]', cg)
    relative = array is not None
    rows = int(array.group(1)) if relative else 0
    declared_inputs = sorted(int(m.group(1)) for m in re.finditer(r'float4\s+nv_input_(\d+)\s*:\s*ATTR\1\b', cg))
    constants = 0
    for name, _, array, resource, container in parsed['unis']:
        if container == 'default':
            if name not in NV2A_DEFAULT_UNIFORMS:
                raise BankError('NV2A reflection: default uniform %s is not one of %s' % (name, ', '.join(NV2A_DEFAULT_UNIFORMS)))
            continue
        if relative:
            if name != 'nv_constants' or array != rows or resource != 0:
                raise BankError('NV2A reflection: buffer uniform %s[%d] at %d, expected nv_constants[%d] at 0'
                                % (name, array, resource, rows))
            constants += 1
            continue
        match = re.fullmatch(r'nv_constant_(\d+)', name)
        if not match or int(match.group(1)) not in slots:
            raise BankError('NV2A reflection: buffer uniform %s is not a declared constant' % name)
        expected = 4 * slots.index(int(match.group(1)))
        if resource != expected:
            raise BankError('NV2A reflection: %s is at word %d, declaration order puts it at %d' % (name, resource, expected))
        constants += 1
    size = parsed['unibufs'].get(0, 0)
    limit = 16 * rows if relative else 16 * len(slots)
    if size > limit:
        raise BankError('NV2A reflection: unibuf is %d bytes, the declared constants take %d' % (size, limit))
    reflected = []
    for name, semantic, _, resource in parsed['attrs']:
        match = re.fullmatch(r'ATTR(\d+)', semantic)
        if not match or name != 'nv_input_%s' % match.group(1) or int(match.group(1)) not in declared_inputs:
            raise BankError('NV2A reflection: attribute %s %s is not a declared input' % (name, semantic))
        reflected.append((int(match.group(1)), resource))
    for index, (number, resource) in enumerate(sorted(reflected)):
        if resource != 4 * index:
            raise BankError('NV2A reflection: attribute ATTR%d is at register %d, expected %d' % (number, resource, 4 * index))
    return {'constants': constants, 'relative': relative, 'attributes': len(reflected)}


# ---------------------------------------------------------------------------------------------------------------
# The bank file (bank_format.h)

def align_up(value):
    return (value + BANK_ALIGNMENT - 1) // BANK_ALIGNMENT * BANK_ALIGNMENT


def pack_bank(identity, entries, synthetic):
    """`entries` is a list of (key bytes, gxp bytes); `synthetic` the five GXPs in SyntheticProgram order. The table is
    sorted by hash, then by key bytes, so the same entries give the same file in any order."""
    if len(synthetic) != SYNTHETIC_COUNT:
        raise BankError('a bank needs %d synthetic programs, not %d' % (SYNTHETIC_COUNT, len(synthetic)))
    table = sorted(((fnv1a64(key), key, gxp) for key, gxp in entries), key=lambda item: (item[0], item[1]))
    for left, right in zip(table, table[1:]):
        if left[1] == right[1]:
            raise BankError('the same key is in the bank twice: %s' % left[1].hex()[:40])
    key_cursor = BANK_HEADER_BYTES + len(table) * BANK_ENTRY_BYTES
    rows = []
    for hash_value, key, _ in table:
        rows.append([hash_value, key_cursor, len(key), 0, 0])
        key_cursor += len(key)
    cursor = align_up(key_cursor)
    for row, (_, _, gxp) in zip(rows, table):
        row[3], row[4] = cursor, len(gxp)
        cursor += align_up(len(gxp))
    slots = []
    for gxp in synthetic:
        slots.append((cursor, len(gxp)))
        cursor += align_up(len(gxp))
    header = BANK_MAGIC + struct.pack('<I', identity['format']) + bytes.fromhex(identity['emitter_sha256'])
    header += struct.pack('<IIII', identity['fast_vertex_lowering'], identity['cg_options_mask'], len(table), BANK_HEADER_BYTES)
    for offset, size in slots:
        header += struct.pack('<II', offset, size)
    header += struct.pack('<I', cursor) + bytes(24)
    assert len(header) == BANK_HEADER_BYTES
    out = bytearray(header)
    for row in rows:
        out += struct.pack('<QIIII', *row)
    for _, key, _ in table:
        out += key
    out += bytes(align_up(len(out)) - len(out))
    for _, _, gxp in table:
        out += gxp + bytes(align_up(len(gxp)) - len(gxp))
    for gxp in synthetic:
        out += gxp + bytes(align_up(len(gxp)) - len(gxp))
    assert len(out) == cursor
    return bytes(out)


def read_bank(data):
    """The Python reader of bank_format.h's layout: the checks BankView::open makes that do not need a build identity,
    and the parsed content."""
    if len(data) < BANK_HEADER_BYTES:
        raise BankError('bank truncated: %d bytes, shorter than the %d-byte header' % (len(data), BANK_HEADER_BYTES))
    if data[:8] != BANK_MAGIC:
        raise BankError('bank magic mismatch: %r' % data[:8])
    fmt = struct.unpack_from('<I', data, 8)[0]
    emitter = bytes(data[12:44])
    fvl, mask, count, table_offset = struct.unpack_from('<IIII', data, 44)
    slots = [struct.unpack_from('<II', data, 60 + 8 * i) for i in range(SYNTHETIC_COUNT)]
    file_size = struct.unpack_from('<I', data, 100)[0]
    reserved = bytes(data[104:128])
    if file_size != len(data):
        raise BankError('bank file size: the header says %d, the file is %d' % (file_size, len(data)))
    header = {'magic': bytes(data[:8]), 'format': fmt, 'emitter_sha256': emitter, 'fast_vertex_lowering': fvl,
              'cg_options_mask': mask, 'entry_count': count, 'table_offset': table_offset, 'file_size': file_size,
              'reserved': reserved}
    if table_offset + count * BANK_ENTRY_BYTES > len(data):
        raise BankError('bank key table lies outside the file')
    entries = []
    previous = 0
    for index in range(count):
        hash_value, key_offset, key_size, gxp_offset, gxp_size = struct.unpack_from(
            '<QIIII', data, table_offset + index * BANK_ENTRY_BYTES)
        if index and hash_value < previous:
            raise BankError('bank key table is not sorted by hash at entry %d' % index)
        previous = hash_value
        if key_offset + key_size > len(data) or gxp_offset + gxp_size > len(data):
            raise BankError('bank entry %d lies outside the file' % index)
        if gxp_offset % BANK_ALIGNMENT:
            raise BankError('bank entry %d GXP offset %d is not 16-byte aligned' % (index, gxp_offset))
        entries.append({'hash': hash_value, 'key': bytes(data[key_offset:key_offset + key_size]),
                        'gxp_offset': gxp_offset, 'gxp': bytes(data[gxp_offset:gxp_offset + gxp_size])})
    synthetic = []
    for index, (offset, size) in enumerate(slots):
        if not offset or not size or offset % BANK_ALIGNMENT or offset + size > len(data):
            raise BankError('bank synthetic program %d is missing or misplaced' % index)
        synthetic.append({'offset': offset, 'gxp': bytes(data[offset:offset + size])})
    return {'header': header, 'entries': entries, 'synthetic': synthetic}


# ---------------------------------------------------------------------------------------------------------------
# The builder

def percentile(values, fraction):
    """Nearest rank."""
    ordered = sorted(values)
    return ordered[max(0, math.ceil(fraction * len(ordered)) - 1)]


class Builder:
    def __init__(self, work, tools, log=print):
        self.work = Path(work)
        self.tools = tools
        self.log = log

    # -- manifest --
    @property
    def manifest_path(self):
        return self.work / 'manifest.json'

    def load(self):
        if not self.manifest_path.is_file():
            raise BankError('no manifest in %s; run collect first' % self.work)
        return json.loads(self.manifest_path.read_text(encoding='utf-8'))

    def save(self, manifest):
        write_text(self.manifest_path, json.dumps(manifest, indent=1, sort_keys=True) + '\n')

    def entry_dir(self, entry):
        return self.work / 'e' / entry['id']

    # -- collect --
    def collect(self, identity_dirs, xbe, miss_files=()):
        require_outside_repository(self.work, 'work folder')
        for folder in identity_dirs:
            require_outside_repository(folder, 'identity folder')
        for miss_file in miss_files:
            require_outside_repository(miss_file, 'miss file')
        if xbe is not None:
            require_outside_repository(xbe, 'XBE')
        identity = self.tools.identity()
        compiler = self.tools.compiler_identity()
        entries = {}

        def add(key, origin, description=''):
            family = family_of_key(key)
            entry_id = '%016x' % fnv1a64(key)
            found = entries.get(entry_id)
            if found is not None:
                if found['key_hex'] != key.hex():
                    raise BankError('two keys share the 64-bit hash %s' % entry_id)
                if origin not in found['origins']:
                    found['origins'].append(origin)
                return
            entry = {'id': entry_id, 'family': family, 'key_hex': key.hex(), 'origins': [origin],
                     'description': description, 'profile': 'sce_vp_psp2' if key[0] < 2 else 'sce_fp_psp2'}
            if family == 'nv2a-vertex':
                # u8 family, u8 lowering, u8 points, u8 gles2_arithmetic, u32 word count (program_keys.h, format 4).
                # Lowering 0 strict, 1 bounded, 2 native (spec M27-D2).
                if len(key) < 8 or key[1] > 2 or key[2] > 1 or key[3] > 1:
                    raise BankError('NV2A vertex key %s is malformed' % entry_id)
                entry['lowering'] = ('strict', 'bounded', 'native')[key[1]]
                entry['points'] = bool(key[2])
                entry['gles2_arithmetic'] = bool(key[3])
            if family == 'fixed-vertex':
                # The key's last byte (program_keys.h, bank format 3): the GLES2-arithmetic twin of --gxm-gles2-compat,
                # compiled at vitaGL's settings (options_for).
                entry['gles2_arithmetic'] = len(key) >= 13 and key[12] == 1
            entries[entry_id] = entry

        files = 0
        identity_nv2a = set()
        for folder in identity_dirs:
            folder = Path(folder)
            if not folder.is_dir():
                raise BankError('identity folder %s does not exist' % folder)
            found = sorted(folder.glob('*.gxmkey'))
            if not found:
                raise BankError('no identity files (*.gxmkey) in %s' % folder)
            for path in found:
                ident = parse_identity_file(path.read_text(encoding='utf-8'), path.name)
                if path.name != '%016x.gxmkey' % fnv1a64(ident.key):
                    raise BankError('%s: file name does not match the FNV-1a 64 hash of its key (%016x)'
                                    % (path, fnv1a64(ident.key)))
                # An FVL-off run draws every NV2A program strict, so its keys are all valid keys of an FVL-on bank
                # (which holds the strict twin of every bounded program, spec M17-D11); only the bounded lowering
                # is missing from them, and the XBE scan below adds it for every program ('both'). A run with the
                # lowering on holds bounded keys an FVL-off bank must not carry, so that direction stays refused.
                if ident.fast_vertex_lowering > identity['fast_vertex_lowering']:
                    raise BankError('%s was collected with fast-vertex-lowering %d; this build (gxm_emit_tool) has %d, '
                                    'and a bank must be built with the value of the build that uses it (identities '
                                    'collected with the lowering off are accepted by a build with it on)'
                                    % (path, ident.fast_vertex_lowering, identity['fast_vertex_lowering']))
                add(ident.key, 'identities:' + folder.name, ident.description)
                if ident.family == 'nv2a-vertex':
                    identity_nv2a.add('%016x' % fnv1a64(ident.key))
                files += 1
        # The keys a device run missed (spec M17-D11), for the next bank. Their derivation state is unknown, so they are
        # held to the identity rule: a bounded NV2A key needs a build with the lowering on, which is the build that
        # produced the miss.
        for miss_file in miss_files:
            miss_file = Path(miss_file)
            if not miss_file.is_file():
                raise BankError('miss file %s does not exist' % miss_file)
            for number, key in parse_miss_file(miss_file.read_text(encoding='utf-8'), miss_file.name):
                if family_of_key(key) == 'nv2a-vertex' and len(key) > 1 and key[1] in (1, 2) and                         not identity['fast_vertex_lowering']:
                    raise BankError('%s:%d is a bounded or native NV2A key, collected with fast-vertex-lowering 1; this build '
                                    '(gxm_emit_tool) has 0, and a bank must be built with the value of the build that '
                                    'uses it' % (miss_file.name, number))
                add(key, 'misses:' + miss_file.name, 'missed on the device')
        scan = None
        scan_ids = set()
        if xbe is not None:
            xbe = Path(xbe)
            if not xbe.is_file():
                raise BankError('XBE %s does not exist' % xbe)
            with tempfile.TemporaryDirectory(prefix='jsrf-gxmbank-') as temporary:
                keys_file = Path(temporary) / 'scan.txt'
                scan = self.tools.scan_xbe(xbe, keys_file, 'both' if identity['fast_vertex_lowering'] else 'strict')
                for line in keys_file.read_text(encoding='utf-8').splitlines():
                    kind, _, hex_text = line.partition(' ')
                    if kind != 'vertex' or not hex_text.strip():
                        raise BankError('XBE scan printed an unexpected line: %s' % line[:60])
                    scanned = bytes.fromhex(hex_text.strip())
                    add(scanned, 'xbe-scan', 'NV2A program of the XBE')
                    scan_ids.add('%016x' % fnv1a64(scanned))
            # The scan enumerates every program the XBE holds, so every NV2A key a route collected must be in it (spec
            # M17-D10: complete by construction). A key that is not names a program built at run time.
            outside = sorted(identity_nv2a - scan_ids)
            scan['identity_keys_outside_scan'] = len(outside)
            if outside:
                self.log('collect: warning: %d NV2A identity key(s) are not in the XBE scan: %s'
                         % (len(outside), ', '.join(outside[:5])))
        # A bounded-qualified draw keys the native program under --gxm-native-vertex-math (spec M27-D2), a run option, so
        # the bank holds the native twin of every bounded program; and a bounded or native program is drawn with its
        # strict twin when the bank lacks it (spec M17-D11): the bank holds that too.
        for entry in list(entries.values()):
            if entry['family'] == 'nv2a-vertex' and entry['lowering'] == 'bounded':
                key = bytearray(bytes.fromhex(entry['key_hex']))
                key[1] = 2
                add(bytes(key), 'native-twin', 'native twin of a bounded program')
        # A stage key's compare is the draw's alpha test (Greater for every material the certificate covers) or Always
        # where the certificate held, which since the region certificate (spec M27-D3) depends on the draw's UVs and
        # camera: a draw may key the one a collected run never keyed, so the bank holds both. Stage key bytes: family,
        # certified_alpha, ..., and its last byte the compare again (program_keys.cpp encode_key).
        for entry in list(entries.values()):
            if entry['family'] == 'stage':
                key = bytearray(bytes.fromhex(entry['key_hex']))
                if len(key) > 2 and key[1] in (4, 7) and key[-1] == key[1]:
                    key[1] = key[-1] = 7 if key[1] == 4 else 4
                    add(bytes(key), 'compare-twin', 'the other certified compare of a stage program')
        for entry in list(entries.values()):
            if entry['family'] == 'nv2a-vertex' and entry['lowering'] in ('bounded', 'native'):
                key = bytearray(bytes.fromhex(entry['key_hex']))
                key[1] = 0
                add(bytes(key), 'strict-twin', 'strict twin of a bounded or native program')
        for index, (name, path, profile) in enumerate(self.tools.synthetic_list()):
            entries['s-' + name] = {'id': 's-' + name, 'family': 'synthetic', 'name': name, 'index': index,
                                    'source': path, 'profile': profile, 'origins': ['repository'],
                                    'description': 'synthetic program from the repository'}
        manifest = {'schema': MANIFEST_SCHEMA, 'identity': identity, 'compiler': compiler,
                    'sources': {'identity_folders': [Path(f).name for f in identity_dirs], 'identity_files': files,
                                'miss_files': [Path(f).name for f in miss_files],
                                'xbe': None if xbe is None else {'name': Path(xbe).name, 'scan': scan}},
                    'entries': [entries[k] for k in sorted(entries)]}
        self.carry_over_results(manifest)
        self.save(manifest)
        count = len(manifest['entries'])
        self.log('collect: %d programs (%d identity files, %d synthetic)' % (count, files, SYNTHETIC_COUNT))
        return manifest

    def carry_over_results(self, manifest):
        """A second collect keeps the Cg digest, compile and verify results of programs it finds again, so build is
        incremental. The results stay valid only while the same Cg, compiler and options produce them: emit drops the
        Cg digest of a program whose Cg changed, and compile and verify compare their inputs before reusing."""
        if not self.manifest_path.is_file():
            return
        try:
            old = json.loads(self.manifest_path.read_text(encoding='utf-8'))
        except ValueError:
            return
        if old.get('identity') != manifest['identity'] or old.get('compiler') != manifest['compiler']:
            return
        previous = {e['id']: e for e in old.get('entries', [])}
        for entry in manifest['entries']:
            before = previous.get(entry['id'])
            if before and before.get('key_hex') == entry.get('key_hex'):
                for field in ('cg_sha256', 'compile', 'verify'):
                    if field in before:
                        entry[field] = before[field]

    # -- emit --
    def regenerate(self, entry):
        """The Cg the current emitters write for `entry`."""
        if entry['family'] == 'synthetic':
            return (self.tools.repository_root() / entry['source']).read_bytes()
        with tempfile.TemporaryDirectory(prefix='jsrf-gxmbank-') as temporary:
            out = Path(temporary) / 'program.cg'
            info = self.tools.emit(entry['key_hex'], out)
            expected = 'sce_vp_psp2' if entry['family'] in ('nv2a-vertex', 'fixed-vertex') else 'sce_fp_psp2'
            if info.get('profile') != expected:
                raise BankError('%s: the emitter says profile %s, the family %s needs %s'
                                % (entry['id'], info.get('profile'), entry['family'], expected))
            return out.read_bytes()

    def emit(self):
        manifest = self.load()
        for entry in manifest['entries']:
            folder = self.entry_dir(entry)
            folder.mkdir(parents=True, exist_ok=True)
            cg = self.regenerate(entry)
            (folder / 'program.cg').write_bytes(cg)
            digest = sha256_hex(cg)
            if entry.get('cg_sha256') != digest:
                entry.pop('compile', None)
                entry.pop('verify', None)
            entry['cg_sha256'] = digest
        self.save(manifest)
        self.log('emit: %d programs' % len(manifest['entries']))

    def check_cg(self, entry):
        """The Cg on disk is what emit wrote, and what the current emitters write now."""
        disk = (self.entry_dir(entry) / 'program.cg').read_bytes()
        if sha256_hex(disk) != entry.get('cg_sha256'):
            raise BankError('Cg of %s on disk differs from what emit wrote (edited since)' % entry['id'])
        if self.regenerate(entry) != disk:
            raise BankError('Cg of %s differs from the current emitter\'s output; run emit again' % entry['id'])
        return disk

    # -- compile --
    @staticmethod
    def options_for(entry, level):
        # Every NV2A vertex program, strict, bounded and native, is compiled with fast math off (spec M17-D9 "Compile";
        # for the native lowering, M27-D2, it measured one to six cycles cheaper than fast math on the game's programs). psp2cgc's
        # default fast math reassociates sums (a DP4's left-to-right p0+p1+p2+p3 compiled to p0+(p1+(p3+p2))), and the
        # NV2A order is part of what both lowerings reproduce (spec M16-D3a; the GLES2 path compiles every NV2A pair,
        # bounded ones included, with fast math off).
        if entry['family'] == 'nv2a-vertex':
            # The GLES2-arithmetic twin of --gxm-gles2-compat (spec M17-D1): vitaGL's NV2A pair settings (shaderseed
            # psp2cgc_arguments with the strict profile: -O1, -bestprecision, fast math off).
            if entry.get('gles2_arithmetic'):
                return ['-O%d' % level, '-bestprecision', '-nofastmath']
            return ['-O%d' % level, '-nofastmath']
        # Stage and combiner programs compare their alpha with the alpha test's exact threshold, so the order of the
        # alpha's multiplies must be the source's (fast math may reassociate texel1 * (texel0 * diffuse)). It costs a
        # stage program no cycle and saves a combiner one, once the range-proven clamps are gone.
        if entry['family'] in ('stage', 'combiner'):
            return ['-O%d' % level, '-nofastmath']
        # A fixed-function program's GLES2-arithmetic twin (spec M17-D1 "vertex arithmetic", fixed_vertex_key.h) is
        # compiled as vitaGL compiles fixed.vert.glsl on the device (tools/shaderseed psp2cgc_arguments: -O1,
        # -bestprecision, then fast math on), so its transforms are the GLES2 program's instructions.
        if entry.get('gles2_arithmetic'):
            return ['-O%d' % level, '-bestprecision', '-fastmath']
        return ['-O%d' % level]

    @staticmethod
    def requested_level(entry, strict_level):
        # Fragment, bounded vertex, fixed-function and synthetic programs: -O3. Strict NV2A: the qualified level. A
        # fixed-function or NV2A GLES2-arithmetic twin: vitaGL's -O1.
        if entry.get('gles2_arithmetic'):
            return 1
        return strict_level if entry['family'] == 'nv2a-vertex' and entry['lowering'] == 'strict' else 3

    def compile(self, strict_level=3, jobs=1, timeout=600):
        manifest = self.load()
        if self.tools.compiler_path is not None:
            check_compiler(self.tools.compiler_path)
        for entry in manifest['entries']:
            if 'cg_sha256' not in entry:
                raise BankError('%s has no Cg; run emit first' % entry['id'])
            self.check_cg(entry)
        manifest['options'] = dict(manifest.get('options', {}), strict_level=strict_level)

        def build(entry):
            requested = self.requested_level(entry, strict_level)
            previous = entry.get('compile')
            gxp_path = self.entry_dir(entry) / 'program.gxp'
            # A GXP is reused only when it was built from the same Cg, at the same requested level and with the
            # options this builder now gives that level: a change of options (fast math) rebuilds it.
            if (previous and previous.get('ok') and previous.get('cg_sha256') == entry['cg_sha256'] and
                    previous.get('requested_level') == requested and gxp_path.is_file() and
                    previous.get('options') == self.options_for(entry, previous.get('level', requested)) and
                    previous.get('compiler_sha256') == manifest['compiler']['sha256']):
                return entry, previous
            attempts = []
            for level in range(requested, 0, -1):
                options = self.options_for(entry, level)
                result = self.tools.compile(self.entry_dir(entry), entry['key_hex'] if 'key_hex' in entry else entry['id'],
                                            entry['profile'], level, options, timeout)
                if result.ok:
                    warnings = len([l for l in result.log.splitlines() if 'warning' in l.lower()])
                    info = {'ok': True, 'cg_sha256': entry['cg_sha256'], 'requested_level': requested, 'level': level,
                            'options': options, 'warnings': warnings, 'gxp_sha256': sha256_hex(result.gxp),
                            'gxp_size': len(result.gxp), 'compiler_sha256': manifest['compiler']['sha256'],
                            'fallback': None if not attempts else {'from': requested, 'reason': attempts[0]['error']},
                            'attempts': attempts}
                    (self.entry_dir(entry) / 'program.gxp').write_bytes(result.gxp)
                    if result.sdb is not None:
                        write_text(self.entry_dir(entry) / 'program.sdb.xml', result.sdb)
                    return entry, info
                attempts.append({'level': level, 'error': result.log.strip()[:600]})
            return entry, {'ok': False, 'cg_sha256': entry['cg_sha256'], 'requested_level': requested,
                           'error': 'failed at every level: ' + attempts[0]['error'], 'attempts': attempts}

        failures = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            for entry, info in pool.map(build, manifest['entries']):
                entry['compile'] = info
                entry.pop('verify', None) if not info.get('ok') else None
                if not info.get('ok'):
                    failures.append('%s (%s): %s' % (entry['id'], entry['family'], info['error']))
        self.save(manifest)
        fallbacks = len([e for e in manifest['entries'] if e['compile'].get('fallback')])
        self.log('compile: %d programs, %d failed, %d fell back a level' % (len(manifest['entries']), len(failures), fallbacks))
        if failures:
            raise BankError('%d program(s) did not compile:\n  %s' % (len(failures), '\n  '.join(failures)))

    # -- verify --
    def _verify_entry(self, entry, perf_timeout, reflection, allow_bounded_branches):
        folder = self.entry_dir(entry)
        failures, notes = [], []
        info = {'ok': False}
        gxp = (folder / 'program.gxp').read_bytes()
        cg = (folder / 'program.cg').read_text(encoding='utf-8')
        compile_info = entry['compile']
        try:
            check_gxp(gxp, entry['profile'])
        except BankError as error:
            failures.append(str(error))
        sdb_text = None
        sdb_path = folder / 'program.sdb.xml'
        if sdb_path.is_file():
            sdb_text = sdb_path.read_text(encoding='utf-8')
            try:
                check_sdb_options(sdb_text, entry['profile'], compile_info['level'], compile_info['options'])
            except BankError as error:
                failures.append(str(error))
        else:
            failures.append('no SDB was written to check the options against')
        if sdb_text is not None and entry['profile'] == 'sce_vp_psp2':
            try:
                info['texcoords'] = check_texcoord_contiguity(sdb_text)
            except BankError as error:
                failures.append(str(error))
        if reflection and entry['family'] != 'synthetic':
            try:
                info['reflection'] = self._reflect(entry, folder / 'program.gxp', cg)
            except BankError as error:
                failures.append(str(error))
        perf = {'source': 'psp2shaderperf'}
        is_strict = entry['family'] == 'nv2a-vertex' and entry['lowering'] == 'strict'
        is_bounded = entry['family'] == 'nv2a-vertex' and entry['lowering'] == 'bounded'
        # A GLES2-arithmetic twin (spec M17-D1 "vertex arithmetic") is drawn only under --gxm-gles2-compat, the comparison
        # mode, and is compiled as vitaGL compiles its programs: M17-D9's cost rules (parallel mode, no branch, no lda)
        # do not apply to it, and its psp2shaderperf facts are recorded, not checked.
        is_twin = bool(entry.get('gles2_arithmetic'))
        try:
            raw = self.tools.shaderperf(folder / 'program.gxp', perf_timeout)
        except BankError as error:
            raw, failures = None, failures + [str(error)]
        if isinstance(raw, PerfTimeout):
            if is_strict or is_twin:
                perf = {'source': 'timeout', 'cycles': None, 'mode': None, 'sas': None, 'branches': None, 'lda': None,
                        'branches_in_cg': count_cg_branches(cg)}
                notes.append('psp2shaderperf timed out after %d s; the Cg source scan stands in for the disassembly '
                             'scan (%d branching constructs)' % (perf_timeout, perf['branches_in_cg']))
            else:
                failures.append('psp2shaderperf timed out after %d s on a program that must be analysed (parallel mode)' % perf_timeout)
        elif raw is not None:
            try:
                perf.update(parse_shaderperf(raw))
            except BankError as error:
                failures.append(str(error))
            else:
                if not is_strict and not is_twin and (perf['mode'] != 'parallel' or perf['branches']):
                    message = ('%s program is in %s mode with %d branch instruction(s): a data-dependent branch '
                               '(spec M17-D9 wants none)' % (entry['family'], perf['mode'], perf['branches']))
                    if is_bounded and allow_bounded_branches:
                        notes.append('accepted: ' + message)
                    else:
                        failures.append(message)
                memory_buffer = '#pragma memory_buffer' in cg
                perf['demoted_lda'] = 0
                if perf['lda'] and not memory_buffer and not is_twin:
                    # Spec M17-D6: a program whose register buffers fit in the 128 SA registers has no lda; one that does
                    # not fit has the compiler load the demoted data in the primary program.
                    if perf['sas'] < SA_LIMIT:
                        failures.append('%d lda in a register-buffer program that uses %d of %d SA registers'
                                        % (perf['lda'], perf['sas'], SA_LIMIT))
                    else:
                        perf['demoted_lda'] = perf['lda']
        info['perf'] = perf
        info['notes'] = notes
        info['failures'] = failures
        info['ok'] = not failures
        return entry, info

    def _reflect(self, entry, gxp_path, cg):
        family = entry['family']
        text = self.tools.cgnm(gxp_path)
        if family == 'nv2a-vertex':
            return check_nv2a_reflection(cg, text)
        described = self.tools.describe(entry['key_hex'])
        if family == 'fixed-vertex':
            return check_fixed_reflection(described, text)
        return check_fragment_reflection(described, text)

    def verify(self, jobs=1, perf_timeout=60, reflection=True, allow_bounded_branches=False):
        manifest = self.load()
        for entry in manifest['entries']:
            if not entry.get('compile', {}).get('ok'):
                raise BankError('%s did not compile; run compile first' % entry['id'])
        parameters = {'perf_timeout': perf_timeout, 'reflection': reflection, 'allow_bounded_branches': allow_bounded_branches}

        def run(entry):
            previous = entry.get('verify')
            if previous and previous.get('ok') and previous.get('inputs') == dict(parameters, gxp=entry['compile']['gxp_sha256']):
                return entry, previous
            _, info = self._verify_entry(entry, perf_timeout, reflection, allow_bounded_branches)
            info['inputs'] = dict(parameters, gxp=entry['compile']['gxp_sha256'])
            return entry, info

        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            results = list(pool.map(run, manifest['entries']))
        failed = []
        for entry, info in results:
            entry['verify'] = info
            if not info['ok']:
                failed.append('%s (%s): %s' % (entry['id'], entry['family'], '; '.join(info['failures'])))
        self.save(manifest)
        self.log('verify: %d programs, %d failed' % (len(results), len(failed)))
        if failed:
            raise BankError('%d program(s) failed verification:\n  %s' % (len(failed), '\n  '.join(failed)))

    # -- pack --
    def _require_ready(self, manifest):
        identity = self.tools.identity()
        if identity != manifest['identity']:
            raise BankError('the build identity changed since collect: manifest %s, gxm_emit_tool now %s; collect again'
                            % (manifest['identity'], identity))
        if self.tools.compiler_path is not None:
            check_compiler(self.tools.compiler_path)
        for entry in manifest['entries']:
            if not entry.get('verify', {}).get('ok'):
                raise BankError('%s (%s) is not verified; run verify first' % (entry['id'], entry['family']))
            if entry['compile']['gxp_sha256'] != sha256_hex((self.entry_dir(entry) / 'program.gxp').read_bytes()):
                raise BankError('GXP of %s on disk differs from the one compile recorded' % entry['id'])
            self.check_cg(entry)

    def pack(self, output):
        output = Path(output)
        require_outside_repository(output, 'bank output')
        manifest = self.load()
        self._require_ready(manifest)
        entries, synthetic = [], [None] * SYNTHETIC_COUNT
        for entry in manifest['entries']:
            gxp = (self.entry_dir(entry) / 'program.gxp').read_bytes()
            if entry['family'] == 'synthetic':
                synthetic[entry['index']] = gxp
            else:
                entries.append((bytes.fromhex(entry['key_hex']), gxp))
        if any(item is None for item in synthetic):
            raise BankError('a synthetic program is missing from the manifest')
        data = pack_bank(manifest['identity'], entries, synthetic)
        write_atomic(output, data)
        sidecar = {'schema': MANIFEST_SCHEMA, 'bank_sha256': sha256_hex(data), 'bank_bytes': len(data),
                   'identity': manifest['identity'], 'compiler': manifest['compiler'],
                   'options': manifest.get('options', {}), 'sources': manifest['sources'],
                   'entries': [{k: e[k] for k in ('id', 'family', 'key_hex', 'name', 'lowering', 'points', 'profile',
                                                   'origins', 'compile') if k in e}
                               | {'perf': e['verify'].get('perf'), 'notes': e['verify'].get('notes', [])}
                               for e in manifest['entries']]}
        write_text(str(output) + '.manifest.json', json.dumps(sidecar, indent=1, sort_keys=True) + '\n')
        self.log('pack: %s (%d entries + %d synthetic, %d bytes)' % (output, len(entries), SYNTHETIC_COUNT, len(data)))
        return data

    # -- check --
    def check(self, bank):
        bank = Path(bank)
        require_outside_repository(bank, 'bank')
        manifest = self.load()
        identity = self.tools.identity()
        data = bank.read_bytes()
        parsed = read_bank(data)
        header = parsed['header']
        if (header['format'], header['emitter_sha256'].hex(), header['fast_vertex_lowering'], header['cg_options_mask']) != (
                identity['format'], identity['emitter_sha256'], identity['fast_vertex_lowering'], identity['cg_options_mask']):
            raise BankError('the bank\'s build identity (format %d, emitter %s, lowering %d, options %#x) is not the '
                            'identity of this gxm_emit_tool (%s)' % (header['format'], header['emitter_sha256'].hex(),
                                                                      header['fast_vertex_lowering'],
                                                                      header['cg_options_mask'], identity))
        by_key = {e['key']: e for e in parsed['entries']}
        expected = [e for e in manifest['entries'] if e['family'] != 'synthetic']
        if len(by_key) != len(parsed['entries']) or len(expected) != len(parsed['entries']):
            raise BankError('the bank holds %d entries, the manifest %d' % (len(parsed['entries']), len(expected)))
        keys_lines = []
        for entry in expected:
            found = by_key.get(bytes.fromhex(entry['key_hex']))
            if found is None:
                raise BankError('key %s of the manifest is not in the bank' % entry['id'])
            if sha256_hex(found['gxp']) != entry['compile']['gxp_sha256']:
                raise BankError('GXP of %s in the bank differs from the manifest' % entry['id'])
            keys_lines.append('%s %s\n' % ('vertex' if entry['family'] in ('nv2a-vertex', 'fixed-vertex') else 'fragment',
                                           entry['key_hex']))
        for entry in manifest['entries']:
            if entry['family'] == 'synthetic':
                if sha256_hex(parsed['synthetic'][entry['index']]['gxp']) != entry['compile']['gxp_sha256']:
                    raise BankError('synthetic program %s in the bank differs from the manifest' % entry['name'])
        with tempfile.TemporaryDirectory(prefix='jsrf-gxmbank-') as temporary:
            keys_file = Path(temporary) / 'keys.txt'
            write_text(keys_file, ''.join(keys_lines))
            self.tools.check_bank(bank, keys_file)
        self.log('check: %s: %d entries, identity matches, opened by BankView' % (bank, len(expected)))
        return {'entries': len(expected), 'bytes': len(data), 'bankview': True}

    # -- report --
    def report(self, bank=None):
        manifest = self.load()
        families = {}
        failures = 0
        for entry in manifest['entries']:
            row = families.setdefault(entry['family'], {'entries': 0, 'levels': {}, 'gxp_bytes': 0, '_cycles': []})
            row['entries'] += 1
            compile_info = entry.get('compile', {})
            if not compile_info.get('ok') or not entry.get('verify', {}).get('ok'):
                failures += 1
            if compile_info.get('ok'):
                level = str(compile_info['level'])
                row['levels'][level] = row['levels'].get(level, 0) + 1
                row['gxp_bytes'] += compile_info['gxp_size']
            cycles = entry.get('verify', {}).get('perf', {}).get('cycles')
            if cycles is not None:
                row['_cycles'].append(cycles)
        for row in families.values():
            cycles = row.pop('_cycles')
            row['cycles'] = None if not cycles else {
                'count': len(cycles), 'min': min(cycles), 'p50': percentile(cycles, 0.5),
                'p90': percentile(cycles, 0.9), 'p99': percentile(cycles, 0.99), 'max': max(cycles)}
        result = {'families': families, 'failures': failures,
                  'timeouts': len([e for e in manifest['entries'] if e.get('verify', {}).get('perf', {}).get('source') == 'timeout'])}
        if bank is not None:
            result['bank_bytes'] = Path(bank).stat().st_size
        return result


def format_report(report):
    lines = []
    for name, row in sorted(report['families'].items()):
        levels = ', '.join('O%s x%d' % (level, count) for level, count in sorted(row['levels'].items(), reverse=True))
        cycles = row['cycles']
        text = ('%-13s %4d entries  levels: %-18s  GXP bytes %8d' % (name, row['entries'], levels or '-', row['gxp_bytes']))
        if cycles:
            text += '  cycles(n=%d): min %g p50 %g p90 %g p99 %g max %g' % (
                cycles['count'], cycles['min'], cycles['p50'], cycles['p90'], cycles['p99'], cycles['max'])
        lines.append(text)
    lines.append('failures: %d; psp2shaderperf timeouts: %d' % (report['failures'], report['timeouts']))
    if 'bank_bytes' in report:
        lines.append('bank file: %d bytes' % report['bank_bytes'])
    return '\n'.join(lines)


# ---------------------------------------------------------------------------------------------------------------
# Command line

def make_tools(args):
    compiler = args.psp2cgc or os.environ.get('JSRF_PSP2CGC')
    emit_tool = args.emit_tool or os.environ.get('JSRF_GXM_EMIT_TOOL')
    if not emit_tool:
        raise BankError('give gxm_emit_tool with --emit-tool (the gxm_emit_tool target of the build that will load the bank)')
    return SdkTools(emit_tool, compiler=compiler, shaderperf=args.psp2shaderperf, cgnm=args.psp2cgnm)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=['collect', 'emit', 'compile', 'verify', 'pack', 'check', 'report', 'build'])
    parser.add_argument('--work', required=True, type=Path, help='work folder (outside the repository)')
    parser.add_argument('--identities', nargs='*', type=Path, default=[], help='identity folders (*.gxmkey)')
    parser.add_argument('--misses', nargs='*', type=Path, default=[],
                        help='miss files the device wrote (--gxm-miss-file): "vertex <hex>" / "fragment <hex>" lines')
    parser.add_argument('--xbe', type=Path, help='default.xbe, scanned for every NV2A program')
    parser.add_argument('--bank', type=Path, help='bank file to write (pack, build) or read (check, report)')
    parser.add_argument('--emit-tool', type=Path)
    parser.add_argument('--psp2cgc', type=Path)
    parser.add_argument('--psp2shaderperf', type=Path)
    parser.add_argument('--psp2cgnm', type=Path)
    parser.add_argument('--strict-level', type=int, default=3, choices=[1, 2, 3, 4],
                        help='optimization level of strict NV2A vertex programs (-nofastmath); default 3')
    parser.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) - 1))
    parser.add_argument('--perf-timeout', type=int, default=60, help='seconds psp2shaderperf may take per program')
    parser.add_argument('--accept-bounded-branches', action='store_true',
                        help='record, rather than fail, branches in a bounded vertex program (an escape hatch: the bounded Cg is branch-free, '
                             'so a branch is a defect to fix, not to accept)')
    args = parser.parse_args(argv)
    try:
        tools = make_tools(args)
        builder = Builder(args.work, tools)
        steps = {'build': ['collect', 'emit', 'compile', 'verify', 'pack', 'check']}.get(args.command, [args.command])
        for step in steps:
            if step == 'collect':
                builder.collect(args.identities, args.xbe, args.misses)
            elif step == 'emit':
                builder.emit()
            elif step == 'compile':
                builder.compile(strict_level=args.strict_level, jobs=args.jobs)
            elif step == 'verify':
                builder.verify(jobs=args.jobs, perf_timeout=args.perf_timeout,
                               allow_bounded_branches=args.accept_bounded_branches)
            elif step in ('pack', 'check'):
                if not args.bank:
                    raise BankError('%s needs --bank' % step)
                builder.pack(args.bank) if step == 'pack' else builder.check(args.bank)
            elif step == 'report':
                print(format_report(builder.report(args.bank if args.bank and args.bank.is_file() else None)))
        if args.command == 'build':
            print(format_report(builder.report(args.bank)))
    except BankError as error:
        print('gxmbank: %s' % error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
