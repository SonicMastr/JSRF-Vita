#!/usr/bin/env python3
"""Finds functions declared one way by their callers and defined another way, which the linker does not see for C names.

Jet2 builds for 64-bit processors, where an argument takes a whole register whatever its width, so a host function
declaring `unsigned long long` for a parameter the game passes as a 32-bit SIZE_T works there. Under the ARM calling
convention a 64-bit argument goes into an even pair of registers: the function reads registers its caller never set
(host/xapi_names.cpp's GlobalAlloc did). Every unit is compiled to LLVM IR with its build flags, and each name's
`declare` lines are compared with its `define` line by the register classes of the parameters and the result.

Run like vita_build.py, after it (it uses the shadow tree). Prints each disagreement; exit 1 when there is one."""
import collections
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import calls_step
import compiler
import config
import flags
import link
import units

# a define or declare line: the result type, the name, and the parameter list
FUNCTION = re.compile(r'^(define|declare)\s+(.*?)@("[^"]+"|[\w.$]+)\((.*)\)[^()]*(?:\([^()]*\))?[^()]*$')
TYPE = re.compile(r'^\s*(%[\w.":]+|\[[^\]]*\]|\{[^}]*\}|<[^>]*>|ptr|void|float|double|half|i\d+|\.\.\.)')


def classify(text):
    """The registers a value of this IR type takes: w a core register, d a core register pair, f and g a VFP single
    and double."""
    if text == 'ptr' or (text.startswith('i') and int(text[1:]) <= 32):
        return 'w'
    if text == 'i64':
        return 'd'
    if text == 'float':
        return 'f'
    if text == 'double':
        return 'g'
    array = re.match(r'\[(\d+) x (.+)\]$', text)
    if array:
        return classify(array.group(2)) * int(array.group(1))
    return text


def split(parameters):
    parts, depth, current = [], 0, ''
    for character in parameters:
        depth += character in '([{<'
        depth -= character in ')]}>'
        if character == ',' and not depth:
            parts.append(current)
            current = ''
        else:
            current += character
    return parts + [current] if current.strip() else parts


def result_of(prefix):
    """The result type, which stands last before the name, after the linkage and attribute words."""
    found = re.findall(r'(\[\d+ x \w+\]|\{[^}]*\}|<[^>]*>|\bptr\b|\bvoid\b|\bfloat\b|\bdouble\b|\bi\d+\b|%[\w.":]+)',
                       prefix)
    return classify(found[-1]) if found else '?'


def signatures(ir):
    for line in ir.splitlines():
        if not line.startswith(('define', 'declare')):
            continue
        line = re.sub(r'\s*(#\d+|!dbg !\d+|comdat( any)?|\{)\s*', ' ', line).strip()
        match = FUNCTION.match(line)
        if not match or match.group(3).startswith('llvm.') or 'internal ' in match.group(2):
            continue
        parameters = []
        for part in split(match.group(4)):
            found = TYPE.match(part)
            parameters.append(classify(found.group(1)) if found and found.group(1) != '...' else '...')
        yield match.group(1), match.group(3), result_of(match.group(2)), ''.join(parameters)


def core_registers_only(defined, declared, result, expected):
    """A disagreement the calling convention forgives: integers and pointers alone, the callee reading no more of the
    core registers and stack words than the caller set (a K&R declaration, or one with more arguments than are read;
    a result the callee does not give is Jet2's own on every processor)."""
    if result not in (expected, 'void', 'w') or expected not in ('void', 'w'):
        return False
    words = defined.rstrip('.')
    return set(words) <= {'w'} and set(declared) <= {'w', '.'} and ('.' in declared or declared.startswith(words))


def emit(job):
    command, source, folder, number = job
    out = folder / f'{number}.ll'
    result = subprocess.run([*command, '-emit-llvm', '-S', '-g0', str(source), '-o', str(out)], capture_output=True,
                            text=True, errors='replace')
    if result.returncode:
        raise SystemExit(f'abi_check: {source} does not compile:\n{result.stderr[-2000:]}')
    found = list(signatures(out.read_text(errors='replace')))
    out.unlink()
    return source, found


def main():
    paths = config.Paths()
    jobs = []
    for source in units.game_units(paths):
        language = ['clang++', '-std=gnu++17', '-Wno-c++11-narrowing'] if source.suffix == '.cpp' else ['clang', '-std=gnu99']
        jobs.append(([*language, *flags.game(paths)], source))
    for sources, unit_flags in ((units.host_units(paths), flags.host(paths)),
                                (units.platform_units(), flags.platform(paths)),
                                (units.port_units(), flags.host(paths))):
        jobs += [(['clang++', *unit_flags, *calls_step.forced_header(paths, source)], source) for source in sources]

    defined, declared = collections.defaultdict(set), collections.defaultdict(set)
    with tempfile.TemporaryDirectory(prefix='jet2-abi-') as folder, ThreadPoolExecutor(paths.jobs) as pool:
        numbered = [(command, source, Path(folder), n) for n, (command, source) in enumerate(jobs)]
        for source, found in pool.map(emit, numbered):
            game = paths.source in source.parents
            for kind, name, result, parameters in found:
                if game and kind == 'declare' and name in link.ABI_ADAPTERS:
                    name = f'jet2_game_{name}'
                (defined if kind == 'define' else declared)[name].add((result, parameters, source.name))

    disagreements = harmless = 0
    for name in sorted(set(defined) & set(declared)):
        shapes = {(result, parameters) for result, parameters, _ in defined[name]}
        for result, parameters, caller in sorted(declared[name]):
            # a caller that ignores a result (void) is harmless
            if any(parameters == p and (result == r or result == 'void') for r, p in shapes):
                continue
            where = ', '.join(f'{r}({p}) in {s}' for r, p, s in sorted(defined[name])[:3])
            if any(core_registers_only(p, parameters, r, result) for r, p in shapes):
                harmless += 1
                continue
            print(f'{name}: declared {result}({parameters}) in {caller}; defined {where}')
            disagreements += 1
    print(f'abi_check: {len(jobs)} units, {disagreements} disagreements ({harmless} harmless: core registers only)')
    sys.exit(1 if disagreements else 0)


if __name__ == '__main__':
    main()
