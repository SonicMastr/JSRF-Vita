#!/usr/bin/env python3
"""Compiles a folder of Jet2's HLSL (generate.py, or a miss folder from a device) into a bank folder of .gxp files.

    python tools/jet2shaders/build_bank.py --hlsl <folder> --out <folder> [--psp2cgc <path>] [--perf]
                                           [--misses <miss file>]... [--wanted <wanted list>]...

Run on Windows: psp2cgc is a Windows program. It must be the pinned build (tools/gxmbank/gxmbank.py).

<out>/<hash>.gxp          the program for the source whose bytes hash to <hash> (FNV-1a 64, 16 hex digits)
<out>/<hash>-noblur.gxp   the same pixel program without FetchN's blur taps, for draws whose stages do not blur
<out>/<hash>-notest.gxp   (and -noblur-notest) the same without the alpha test, for draws where it cannot fail
<out>/<hash>-noblur-noscale.gxp  (and -noblur-notest-noscale) without the texture scale, for draws whose scales are 1
<out>/<hash>-out<word>.gxp  the vertex program that writes only the outputs word (translate.py), one for each word wanted
<out>/bank.jet2gxm        every program in the one file the device loads (format: jet2/port/gxm/bank.h)
<out>/misses/             the sources recorded in the --misses files, compiled with the rest
<out>/manifest.json       per program: hash, variant, stage, attribute mask, reflected attributes, uniforms (offsets in
                          32-bit words), samplers, discard, compiler options and messages
<out>/work/<name>/        program.cg and psp2cgc's outputs

The programs of fallback/*.cg, ours, which the device draws with when a program is missing, are compiled in as well.
Every pixel entry records the outputs word its program reads, closed. A wanted list has lines "want <mask> <hash>
<outputs>" (jet2/port/gxm/bank.h), written by hand or by the device into its miss file: each names a vertex program
of the sources and a word, and the build compiles that program once more for the word.
Each program's uniforms are checked against the HLSL layout of its cbuffer (the run-time backend copies the host's
structs into uniform buffer 0 as they are) and its attributes against the mask. Everything derives from the game and
from Jet2, so every folder must be outside the repository (AGENTS rule 3).
"""
import argparse
import concurrent.futures
import json
import os
import re
import shutil
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'gxmbank'))

import gxmbank  # noqa: E402
import translate  # noqa: E402

SCHEMA = 1
MAXIMUM_JOBS = 6
PROFILES = {'vertex': 'sce_vp_psp2', 'pixel': 'sce_fp_psp2'}
# -nofastmath: fast math reassociates sums, and the alpha test compares against an exact threshold (the same choice as
# the M17 bank, gxmbank.options_for).
OPTIONS = ('-nofastmath',)


# Raised when compile_entry checks something new, so that programs accepted before are compiled and checked again.
CHECKS = 2

# The programs of a miss (renderer design 3.2), compiled from fallback/*.cg of ours: (id, stage, attribute mask, source,
# definitions). The id is what takes the place of a source hash in the bank; jet2/port/gxm/bank.h has the same numbers.
FALLBACK_FOLDER = Path(__file__).resolve().parent / 'fallback'
FALLBACKS = tuple(
    (colour | texcoord << 1 | untransformed << 2, 'vertex', 0x1 | colour * 0x8 | texcoord * 0x200, 'vertex.cg',
     (('TRANSFORMED', 1 - untransformed), ('HAS_COLOUR', colour), ('HAS_TEXCOORD', texcoord)))
    for untransformed in (0, 1) for texcoord in (0, 1) for colour in (0, 1)) + (
        (8, 'pixel', 0, 'pixel.cg', (('NO_DISCARD', 0),)), (9, 'pixel', 0, 'pixel.cg', (('NO_DISCARD', 1),)))
# Uniform buffer 0 as the fallbacks declare it, which is where the host's constant blocks have those values.
FALLBACK_LAYOUTS = {
    'vertex': {'target': 0, 'viewport': 16, 'range': 32, 'depth': 48, 'skipped': 64, 'world': 320,
               translate.BLOCK_BYTES: 384},
    'pixel': {'skipped': 0, 'alpha_test': 320, translate.BLOCK_BYTES: 336},
}

# The bank file, which jet2/port/gxm/bank.h documents and reads. All numbers are little-endian.
BANK_FILE = 'bank.jet2gxm'
BANK_MAGIC = b'JET2GXMB'
BANK_FORMAT = 2
BANK_HEADER = struct.Struct('<8sIIIIII32s')
BANK_ENTRY = struct.Struct('<QBBHIIIHBBBBH')
BANK_ATTRIBUTE = struct.Struct('<BBH')
BANK_ALIGNMENT = 16
BANK_STAGES = {'vertex': 0, 'pixel': 1}
BANK_VARIANTS = {'full': 0, 'noblur': 1, 'fallback': 2, 'notest': 3, 'noblur-notest': 4, 'noblur-noscale': 5,
                 'noblur-notest-noscale': 6, 'outputs': 7}
BANK_DISCARD, BANK_DEPTH_WRITE = 1, 2
WANT_LINE = re.compile(rb'want ([0-9a-f]{4}) ([0-9a-f]{16}) ([0-9a-f]{3})')
VECTOR_BYTES = 16          # the host's vertices are one float4 an input


def bank_name(data):
    return '%016x' % gxmbank.fnv1a64(data)


def entry_name(name_hash, variant, outputs=translate.ALL_OUTPUTS):
    if variant == 'outputs':
        return '%s-out%03x' % (name_hash, outputs)
    return name_hash + ('' if variant == 'full' else '-' + variant)


def sdk_tools(compiler):
    """gxmbank's SDK wrapper; it has no emitter here."""
    return gxmbank.SdkTools(Path('no-emitter'), compiler=compiler)


def parse_reflection(text):
    """psp2cgnm's symbol list: gxmbank's attributes, buffers and uniforms, plus samplers and program properties."""
    parsed = gxmbank.parse_cgnm(text)
    parsed['samplers'], parsed['discard'], parsed['depth_write'] = [], False, False
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 6 and parts[0] == 'smp':
            parsed['samplers'].append((parts[1], parts[2], int(parts[5])))
        elif parts[:1] == ['discard']:
            parsed['discard'] = parts[1:] == ['1']
        elif parts[:1] == ['depth_write']:
            parsed['depth_write'] = parts[1:] == ['1']
    return parsed


def check_layout(layout, parsed):
    """Every uniform psp2cgc placed is where the HLSL cbuffer has it, and in buffer 0."""
    for name, _, _, resource, container in parsed['unis']:
        if container != '0':
            raise gxmbank.BankError('uniform %s is in container %s, not uniform buffer 0' % (name, container))
        if layout.get(name) != resource * 4:
            raise gxmbank.BankError('uniform %s is at byte %d, the HLSL cbuffer has it at %s'
                                    % (name, resource * 4, layout.get(name)))
    size = parsed['unibufs'].get(0, 0)
    if size > layout[translate.BLOCK_BYTES]:
        raise gxmbank.BankError('uniform buffer 0 is %d bytes, the HLSL cbuffer %d'
                                % (size, layout[translate.BLOCK_BYTES]))


def check_attributes(mask, parsed):
    for name, semantic, _, _ in parsed['attrs']:
        found = re.fullmatch(r'ATTR(\d+)', semantic)
        if found and not mask & 1 << int(found.group(1)):
            raise gxmbank.BankError('attribute %s (%s) is outside the source\'s mask %#06x' % (name, semantic, mask))


def error_kind(log):
    """The first error of a compiler log with names and numbers taken out, to group failures by."""
    found = re.search(r'error (D\d+): ([^\n]*)', log)
    text = '%s %s' % found.groups() if found else (log.strip().splitlines() or ['no message'])[0]
    text = re.sub(r"'[^']*'", "'...'", text)
    return re.sub(r'(?<![A-Za-z\d])\d+', 'N', text).strip()


def stride_of(mask):
    """The bytes of a vertex of a program whose source declares the inputs in mask: the host packs them in order."""
    return VECTOR_BYTES * bin(mask).count('1')


def attribute_offset(mask, attribute):
    return stride_of(mask & ((1 << attribute) - 1))


def miss_records(data):
    """The records of the file the device appends to (jet2/port/gxm/bank.h), as (kind, value): ('miss', source) for
    "miss <stage> <mask> <hash> <length>\\n", the source and "\\n"; ('want', (mask, hash, outputs)) for
    "want <mask> <hash> <outputs>\\n". A list written by hand may also hold empty lines and # comments. A record cut
    short at the end is dropped."""
    at = 0
    while at < len(data):
        line_end = data.find(b'\n', at)
        cut = line_end < 0
        next_line = len(data) if cut else line_end + 1
        line = data[at:len(data) if cut else line_end].rstrip(b'\r')
        if not line or line.startswith(b'#'):
            at = next_line
            continue
        if line.startswith(b'want '):
            found = WANT_LINE.fullmatch(line)
            if found:
                mask, name_hash, outputs = found.groups()
                yield 'want', (int(mask, 16), name_hash.decode(), int(outputs, 16))
            elif not cut:
                raise gxmbank.BankError('not a want line at byte %d' % at)
            at = next_line
            continue
        if cut:
            return
        header = line.split(b' ')
        if len(header) != 5 or header[0] != b'miss' or not header[4].isdigit():
            raise gxmbank.BankError('not a miss record at byte %d' % at)
        start, length = line_end + 1, int(header[4])
        if start + length + 1 > len(data):
            return
        source = data[start:start + length]
        if data[start + length:start + length + 1] != b'\n' or bank_name(source).encode() != header[3]:
            raise gxmbank.BankError('the miss record at byte %d is damaged; its source does not have its hash' % at)
        yield 'miss', source
        at = start + length + 1


def parse_miss_file(data):
    """The sources in the miss file."""
    return [value for kind, value in miss_records(data) if kind == 'miss']


def parse_wanted(data):
    """The vertex programs wanted: the set of (mask, hash, outputs) of the want lines."""
    return {value for kind, value in miss_records(data) if kind == 'want'}


def pack(entries):
    """The bank file of the compiled entries, and their programs' bytes read through 'gxp'."""
    records = {}
    for entry in entries:
        if entry['ok']:
            key = (int(entry['hash'], 16), BANK_STAGES[entry['stage']], BANK_VARIANTS[entry['variant']],
                   entry['attribute_mask'], entry['outputs'])
            records[key] = entry
    keys = sorted(records)
    table_offset = BANK_HEADER.size
    reflection_offset = table_offset + BANK_ENTRY.size * len(keys)
    reflection, attribute_runs = bytearray(), []
    for key in keys:
        mask, run = key[3], []
        for name, semantic, _, resource in records[key]['attributes']:
            found = re.fullmatch(r'ATTR(\d+)', semantic)
            if not found or resource > 255:
                raise gxmbank.BankError('%s: attribute %s (%s) at resource %d does not fit the bank'
                                        % (records[key]['name'], name, semantic, resource))
            number = int(found.group(1))
            run.append((number, resource, attribute_offset(mask, number)))
        attribute_runs.append((reflection_offset + len(reflection), len(run)))
        for item in sorted(run):
            reflection += BANK_ATTRIBUTE.pack(*item)

    table, programs = bytearray(), bytearray()
    programs_offset = -(-(reflection_offset + len(reflection)) // BANK_ALIGNMENT) * BANK_ALIGNMENT
    for key, (run_offset, run_length) in zip(keys, attribute_runs):
        entry = records[key]
        samplers = cubes = 0
        for name, kind, unit in entry['samplers']:
            if kind not in ('2D', 'CUBE') or unit > 7:
                raise gxmbank.BankError('%s: sampler %s (%s, unit %d) does not fit the bank'
                                        % (entry['name'], name, kind, unit))
            samplers |= 1 << unit
            cubes |= (kind == 'CUBE') << unit
        flags = BANK_DISCARD * entry['discard'] | BANK_DEPTH_WRITE * entry['depth_write']
        # A GXP states its own size; the loader requires the slot to hold that rounded up to a word.
        program = entry['gxp'] + bytes(-len(entry['gxp']) % 4)
        programs += bytes(-len(programs) % BANK_ALIGNMENT)
        table += BANK_ENTRY.pack(key[0], key[1], key[2], key[3], programs_offset + len(programs), len(program),
                                 run_offset, entry['buffer_bytes'], samplers, cubes, run_length, flags, key[4])
        programs += program

    size = programs_offset + len(programs)
    compiler = bytes.fromhex(records[keys[0]]['compiler_sha256']) if keys else bytes(32)
    header = BANK_HEADER.pack(BANK_MAGIC, BANK_FORMAT, size, len(keys), table_offset, reflection_offset,
                              len(reflection), compiler)
    body = header + table + reflection
    return body + bytes(programs_offset - len(body)) + programs


def variants_of(source, reference=False):
    """The programs of a source: every one a draw may take."""
    variants = ('full', 'noblur') if translate.has_blur(source) else ('full',)
    if translate.has_alpha_test(source):
        variants += tuple('notest' if v == 'full' else 'noblur-notest' for v in variants)
    # The device takes a program without the texture scale only where it takes the one without blur too.
    if not reference and translate.has_blur(source) and translate.has_plain_read(source):
        variants += tuple(v + '-noscale' for v in variants if v.startswith('noblur'))
    return variants


def compile_program(tools, folder, name, profile, level, timeout):
    """(result, options used). psp2cgc 3.5 crashes (D0409, internal compiler error) on some of the vertex programs at
    -O3 and compiles the same text one level down, so an internal error is retried at each lower level."""
    while True:
        options = ['-O%d' % level] + list(OPTIONS)
        compiled = tools.compile(folder, name, profile, level, options, timeout)
        if compiled.ok or 'D0409' not in compiled.log or level == 0:
            return compiled, options
        level -= 1


def build_one(source_path, variant, out, tools, level, timeout, previous, reference=False,
              outputs=translate.ALL_OUTPUTS, half=False):
    """One program of a source: `variant` says which of its switches it is compiled with, and for the variant 'outputs'
    `outputs` is the word the vertex program writes. half: a pixel program computes its colours in half precision."""
    data = source_path.read_bytes()
    entry = {'name': entry_name(bank_name(data), variant, outputs), 'hash': bank_name(data), 'variant': variant,
             'source': source_path.name, 'source_bytes': len(data), 'ok': False}
    try:
        result = translate.translate(data.decode('utf-8'), blur=not variant.startswith('noblur'),
                                     alpha_test='notest' not in variant, reference=reference,
                                     scale=not variant.endswith('-noscale'), outputs=outputs, half=half)
    except translate.TranslateError as error:
        entry.update(error_kind='translate: %s' % error, messages=str(error))
        return entry
    entry.update(stage=result.stage, attribute_mask=result.attribute_mask,
                 outputs=translate.close_outputs(result.outputs))
    return compile_entry(entry, result.cg.encode('utf-8'), result.layout, out, tools, level, timeout, previous)


def compile_entry(entry, cg, layout, out, tools, level, timeout, previous):
    """Compiles one Cg program, checks what the compiler reflects against what the device will assume, and writes the
    program. entry holds what is known before compiling; layout is uniform buffer 0 as the host fills it."""
    name = entry['name']
    key = {'cg_sha256': gxmbank.sha256_hex(cg), 'requested': ['-O%d' % level] + list(OPTIONS),
           'compiler_sha256': tools.compiler_identity()['sha256'], 'checks': CHECKS}
    gxp_path = out / (name + '.gxp')
    if previous and previous.get('ok') and all(previous.get(k) == v for k, v in key.items()) and gxp_path.is_file():
        # the word comes from this translation: a manifest of an older builder has none
        return dict(previous, source=entry['source'], outputs=entry['outputs'])
    entry.update(key)
    folder = out / 'work' / name
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'program.cg').write_bytes(cg)
    compiled, options = compile_program(tools, folder, name, PROFILES[entry['stage']], level, timeout)
    entry.update(messages=compiled.log, options=options)
    if not compiled.ok:
        entry['error_kind'] = error_kind(compiled.log)
        gxp_path.unlink(missing_ok=True)
        return entry
    gxp_path.write_bytes(compiled.gxp)
    try:
        parsed = parse_reflection(tools.cgnm(gxp_path))
        check_layout(layout, parsed)
        check_attributes(entry['attribute_mask'], parsed)
        if entry['stage'] == 'vertex':
            # The device patches fragment programs without a vertex program to remap texture coordinates with.
            if compiled.sdb is None:
                raise gxmbank.BankError('the compiler wrote no SDB to read the outputs from')
            gxmbank.check_texcoord_contiguity(compiled.sdb)
    except gxmbank.BankError as error:
        entry.update(error_kind='reflection: ' + error_kind(str(error)), messages=str(error))
        return entry
    entry.update(ok=True, gxp_bytes=len(compiled.gxp), block_bytes=layout[translate.BLOCK_BYTES],
                 buffer_bytes=parsed['unibufs'].get(0, 0),
                 attributes=[list(item) for item in parsed['attrs']],
                 uniforms=[list(item) for item in parsed['unis']],
                 samplers=[list(item) for item in parsed['samplers']],
                 discard=parsed['discard'], depth_write=parsed['depth_write'])
    return entry


def build_fallback(fallback, out, tools, level, timeout, previous):
    identifier, stage, mask, source, defines = fallback
    name_hash = '%016x' % identifier
    entry = {'name': entry_name(name_hash, 'fallback'), 'hash': name_hash, 'variant': 'fallback', 'source': source,
             'stage': stage, 'attribute_mask': mask, 'outputs': translate.ALL_OUTPUTS, 'ok': False}
    text = ''.join('#define %s %d\n' % item for item in defines)
    text += (FALLBACK_FOLDER / source).read_text(encoding='utf-8')
    return compile_entry(entry, text.encode('utf-8'), FALLBACK_LAYOUTS[stage], out, tools, level, timeout, previous)


def measure(entry, out, tools, timeout):
    """psp2shaderperf's estimate of one program (static, longest path)."""
    report = tools.shaderperf(out / (entry['name'] + '.gxp'), timeout)
    if isinstance(report, gxmbank.PerfTimeout):
        return {'timeout': True}
    return gxmbank.parse_shaderperf(report)


def require_parallel(entry):
    """Fails a vertex entry that psp2shaderperf does not report in parallel mode. A program with dynamic flow control
    runs per instance, one vertex a thread, where parallel mode runs up to four (Graphics Internals Guide, lines
    236-237); every vertex program of the bank is written to stay parallel (translate.py, fallback/vertex.cg)."""
    mode = entry['perf'].get('mode', 'unreported')   # a psp2shaderperf timeout reports none
    if mode != 'parallel':
        entry.update(ok=False, error_kind='perf: %s mode' % mode,
                     messages='psp2shaderperf reports this vertex program in %s mode' % mode)


def previous_entries(out):
    path = out / 'manifest.json'
    if not path.is_file():
        return {}
    return {e['name']: e for e in json.loads(path.read_text(encoding='utf-8'))['entries']}


def missed_sources(misses, folder):
    """Writes the sources recorded in the miss files into folder and returns their paths."""
    paths = {}
    for miss_file in misses:
        for source in parse_miss_file(Path(miss_file).read_bytes()):
            folder.mkdir(parents=True, exist_ok=True)
            path = folder / (bank_name(source) + '.hlsl')
            path.write_bytes(source)
            paths[path.name] = path
    return [paths[name] for name in sorted(paths)]


def vertex_sources(sources):
    """{(hash, attribute mask): path} of the vertex programs among the sources."""
    found = {}
    for path in sources:
        data = path.read_bytes()
        text = data.decode('utf-8')
        if translate.stage_of(text) == 'vertex':
            found[(bank_name(data), translate.attribute_mask(text))] = path
    return found


def wanted_variants(files, sources):
    """The vertex programs the wanted lists ask for, {entry name: (path, 'outputs', word)}, and how many wants name a
    program that is not among the sources. The device only records closed words, so another is a mistake in a list."""
    wants = set()
    for path in files:
        wants |= parse_wanted(Path(path).read_bytes())
    vertex = vertex_sources(sources)
    variants, absent = {}, 0
    for mask, name_hash, word in sorted(wants, key=lambda item: (item[1], item[0], item[2])):
        if word > translate.ALL_OUTPUTS or translate.close_outputs(word) != word:
            raise gxmbank.BankError('the wanted word %03x of %s is not closed' % (word, name_hash))
        path = vertex.get((name_hash, mask))
        if path is None:
            absent += 1
        elif word != translate.ALL_OUTPUTS:
            variants[entry_name(name_hash, 'outputs', word)] = (path, 'outputs', word)
    return variants, absent


def build(hlsl, out, tools, jobs=MAXIMUM_JOBS, level=3, timeout=600, perf=False, log=print, misses=(), fallbacks=True,
          reference=False, wanted=(), half=False):
    """Compiles every *.hlsl of the folder, the sources recorded in the miss files and the fallbacks into out, writes
    out/manifest.json and packs out/BANK_FILE. Returns the manifest. reference=True builds the second bank of the
    device's frame compare: the same programs without the cost rules (translate.translate). The want lines of the
    wanted lists and of the miss files add the vertex programs written for an outputs word. half=True builds the pixel
    programs with their colours in half precision (translate.rule_half_precision); the float bank is then the one to
    compare its frames against."""
    hlsl, out = Path(hlsl), Path(out)
    gxmbank.require_outside_repository(hlsl, 'source folder')
    gxmbank.require_outside_repository(out, 'bank folder')
    out.mkdir(parents=True, exist_ok=True)
    sources = sorted(hlsl.glob('*.hlsl')) + missed_sources(misses, out / 'misses')
    if not sources:
        raise gxmbank.BankError('no *.hlsl in %s' % hlsl)
    compiler = tools.compiler_identity()
    before = previous_entries(out)
    jobs = min(max(1, jobs), MAXIMUM_JOBS)

    programs = {}
    for path in sources:
        data = path.read_bytes()
        for variant in variants_of(data.decode('utf-8'), reference):
            programs.setdefault(entry_name(bank_name(data), variant), (path, variant, translate.ALL_OUTPUTS))
    variants, absent = wanted_variants(list(wanted) + list(misses), sources)
    programs.update(variants)

    def one(item):
        name, (path, variant, outputs) = item
        return build_one(path, variant, out, tools, level, timeout, before.get(name), reference, outputs, half)

    def fallback(item):
        name = entry_name('%016x' % item[0], 'fallback')
        return build_fallback(item, out, tools, level, timeout, before.get(name))

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        entries = list(pool.map(one, programs.items()))
        if fallbacks:
            entries += list(pool.map(fallback, FALLBACKS))
        # Every vertex program is measured, for require_parallel; the rest only with perf. A reference build is the
        # programs as they were, some of them per instance, so it is not checked.
        todo = [e for e in entries
                if e['ok'] and 'perf' not in e and (perf or (e['stage'] == 'vertex' and not reference))]
        for entry, found in zip(todo, pool.map(lambda e: measure(e, out, tools, 120), todo)):
            entry['perf'] = found
    if not reference:
        for entry in entries:
            if entry['ok'] and entry['stage'] == 'vertex':
                require_parallel(entry)
    manifest = {'schema': SCHEMA, 'compiler': compiler, 'entries': entries}
    gxmbank.write_text(out / 'manifest.json', json.dumps(manifest, indent=1, sort_keys=True) + '\n')
    packed = pack([dict(e, gxp=(out / (e['name'] + '.gxp')).read_bytes()) for e in entries if e['ok']])
    (out / BANK_FILE).write_bytes(packed)
    summarize(entries, log)
    if absent:
        log('bank: %d wanted vertex programs have no source here' % absent)
    log('%s: %d bytes' % (BANK_FILE, len(packed)))
    return manifest


def summarize(entries, log):
    failed = [e for e in entries if not e['ok']]
    log('bank: %d programs, %d compiled, %d failed' % (len(entries), len(entries) - len(failed), len(failed)))
    kinds = {}
    for entry in failed:
        kinds.setdefault(entry['error_kind'], []).append(entry['source'])
    for kind, sources in sorted(kinds.items(), key=lambda item: -len(item[1])):
        log('  %d x %s (first: %s)' % (len(sources), kind, sources[0]))
    for stage in ('vertex', 'pixel'):
        measured = [e for e in entries if e.get('stage') == stage and 'cycles' in e.get('perf', {})]
        if not measured:
            continue
        cycles = [e['perf']['cycles'] for e in measured]
        log('psp2shaderperf %s: %d measured, median %g, 90th percentile %g, worst %g cycles'
            % (stage, len(measured), gxmbank.percentile(cycles, 0.5), gxmbank.percentile(cycles, 0.9), max(cycles)))
        for entry in sorted(measured, key=lambda e: -e['perf']['cycles'])[:20]:
            perf = entry['perf']
            log('  %7.2f cycles  %s mode  %3d temps %3d SAs  %s %s'
                % (perf['cycles'], perf['mode'], perf['temps'], perf['sas'], entry['source'], entry['variant']))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--hlsl', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--psp2cgc', default=os.environ.get('JSRF_PSP2CGC') or shutil.which('psp2cgc'))
    parser.add_argument('--jobs', type=int, default=MAXIMUM_JOBS, help='processes at once (at most %d)' % MAXIMUM_JOBS)
    parser.add_argument('--level', type=int, default=3, choices=[0, 1, 2, 3])
    parser.add_argument('--perf', action='store_true', help='run psp2shaderperf over the compiled programs')
    parser.add_argument('--reference', action='store_true',
                        help='translate without the M29b cost rules: the bank the device compares the new one against')
    parser.add_argument('--half', action='store_true',
                        help='pixel programs compute their colours in half precision (a result may differ from the '
                             "float bank's by a step of 1/255)")
    parser.add_argument('--misses', action='append', default=[], type=Path,
                        help="a miss file from a device run; its sources are compiled too")
    parser.add_argument('--wanted', action='append', default=[], type=Path,
                        help='a list of "want" lines; the vertex programs they name are compiled for their words')
    options = parser.parse_args()
    try:
        if not options.psp2cgc:
            raise gxmbank.BankError('no psp2cgc given (--psp2cgc or JSRF_PSP2CGC)')
        manifest = build(options.hlsl, options.out, sdk_tools(options.psp2cgc), jobs=options.jobs,
                         level=options.level, perf=options.perf, misses=options.misses, reference=options.reference,
                         wanted=options.wanted, half=options.half)
    except gxmbank.BankError as error:
        sys.stderr.write('build_bank: %s\n' % error)
        return 2
    return 1 if any(not e['ok'] for e in manifest['entries']) else 0


if __name__ == '__main__':
    sys.exit(main())
