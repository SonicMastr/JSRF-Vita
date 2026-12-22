#!/usr/bin/env python3
"""Compiles a folder of Jet2's HLSL (generate.py, or a miss folder from a device) into a bank folder of .gxp files.

    python tools/jet2shaders/build_bank.py --hlsl <folder> --out <folder> [--psp2cgc <path>] [--perf]

Run on Windows: psp2cgc is a Windows program. It must be the pinned build (tools/gxmbank/gxmbank.py).

<out>/<hash>.gxp          the program for the source whose bytes hash to <hash> (FNV-1a 64, 16 hex digits)
<out>/<hash>-noblur.gxp   the same pixel program without FetchN's blur taps, for draws whose stages do not blur
<out>/manifest.json       per program: hash, variant, stage, attribute mask, reflected attributes, uniforms (offsets in
                          32-bit words), samplers, discard, compiler options and messages
<out>/work/<name>/        program.cg and psp2cgc's outputs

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


def bank_name(data):
    return '%016x' % gxmbank.fnv1a64(data)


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


def variants_of(source):
    return ('full', 'noblur') if translate.has_blur(source) else ('full',)


def compile_program(tools, folder, name, profile, level, timeout):
    """(result, options used). psp2cgc 3.5 crashes (D0409, internal compiler error) on some of the vertex programs at
    -O3 and compiles the same text one level down, so an internal error is retried at each lower level."""
    while True:
        options = ['-O%d' % level] + list(OPTIONS)
        compiled = tools.compile(folder, name, profile, level, options, timeout)
        if compiled.ok or 'D0409' not in compiled.log or level == 0:
            return compiled, options
        level -= 1


def build_one(source_path, variant, out, tools, level, timeout, previous):
    data = source_path.read_bytes()
    name = bank_name(data) + ('' if variant == 'full' else '-' + variant)
    entry = {'name': name, 'hash': bank_name(data), 'variant': variant, 'source': source_path.name,
             'source_bytes': len(data), 'ok': False}
    try:
        result = translate.translate(data.decode('utf-8'), blur=variant == 'full')
    except translate.TranslateError as error:
        entry.update(error_kind='translate: %s' % error, messages=str(error))
        return entry
    entry.update(stage=result.stage, attribute_mask=result.attribute_mask)
    cg = result.cg.encode('utf-8')
    key = {'cg_sha256': gxmbank.sha256_hex(cg), 'requested': ['-O%d' % level] + list(OPTIONS),
           'compiler_sha256': tools.compiler_identity()['sha256']}
    gxp_path = out / (name + '.gxp')
    if previous and previous.get('ok') and all(previous.get(k) == v for k, v in key.items()) and gxp_path.is_file():
        return dict(previous, source=source_path.name)
    entry.update(key)
    folder = out / 'work' / name
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'program.cg').write_bytes(cg)
    compiled, options = compile_program(tools, folder, name, PROFILES[result.stage], level, timeout)
    entry.update(messages=compiled.log, options=options)
    if not compiled.ok:
        entry['error_kind'] = error_kind(compiled.log)
        gxp_path.unlink(missing_ok=True)
        return entry
    gxp_path.write_bytes(compiled.gxp)
    try:
        parsed = parse_reflection(tools.cgnm(gxp_path))
        check_layout(result.layout, parsed)
        check_attributes(result.attribute_mask, parsed)
    except gxmbank.BankError as error:
        entry.update(error_kind='reflection: ' + error_kind(str(error)), messages=str(error))
        return entry
    entry.update(ok=True, gxp_bytes=len(compiled.gxp), block_bytes=result.layout[translate.BLOCK_BYTES],
                 buffer_bytes=parsed['unibufs'].get(0, 0),
                 attributes=[list(item) for item in parsed['attrs']],
                 uniforms=[list(item) for item in parsed['unis']],
                 samplers=[list(item) for item in parsed['samplers']],
                 discard=parsed['discard'], depth_write=parsed['depth_write'])
    return entry


def measure(entry, out, tools, timeout):
    """psp2shaderperf's estimate of one program (static, longest path)."""
    report = tools.shaderperf(out / (entry['name'] + '.gxp'), timeout)
    if isinstance(report, gxmbank.PerfTimeout):
        return {'timeout': True}
    return gxmbank.parse_shaderperf(report)


def previous_entries(out):
    path = out / 'manifest.json'
    if not path.is_file():
        return {}
    return {e['name']: e for e in json.loads(path.read_text(encoding='utf-8'))['entries']}


def build(hlsl, out, tools, jobs=MAXIMUM_JOBS, level=3, timeout=600, perf=False, log=print):
    hlsl, out = Path(hlsl), Path(out)
    gxmbank.require_outside_repository(hlsl, 'source folder')
    gxmbank.require_outside_repository(out, 'bank folder')
    sources = sorted(hlsl.glob('*.hlsl'))
    if not sources:
        raise gxmbank.BankError('no *.hlsl in %s' % hlsl)
    out.mkdir(parents=True, exist_ok=True)
    compiler = tools.compiler_identity()
    before = previous_entries(out)
    jobs = min(max(1, jobs), MAXIMUM_JOBS)

    def one(item):
        path, variant = item
        name = bank_name(path.read_bytes()) + ('' if variant == 'full' else '-' + variant)
        return build_one(path, variant, out, tools, level, timeout, before.get(name))

    wanted = [(path, variant) for path in sources
              for variant in variants_of(path.read_bytes().decode('utf-8'))]
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        entries = list(pool.map(one, wanted))
        if perf:
            todo = [e for e in entries if e['ok'] and 'perf' not in e]
            for entry, found in zip(todo, pool.map(lambda e: measure(e, out, tools, 120), todo)):
                entry['perf'] = found
    manifest = {'schema': SCHEMA, 'compiler': compiler, 'entries': entries}
    gxmbank.write_text(out / 'manifest.json', json.dumps(manifest, indent=1, sort_keys=True) + '\n')
    summarize(entries, log)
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
    options = parser.parse_args()
    try:
        if not options.psp2cgc:
            raise gxmbank.BankError('no psp2cgc given (--psp2cgc or JSRF_PSP2CGC)')
        manifest = build(options.hlsl, options.out, sdk_tools(options.psp2cgc), jobs=options.jobs,
                         level=options.level, perf=options.perf)
    except gxmbank.BankError as error:
        sys.stderr.write('build_bank: %s\n' % error)
        return 2
    return 1 if any(not e['ok'] for e in manifest['entries']) else 0


if __name__ == '__main__':
    sys.exit(main())
