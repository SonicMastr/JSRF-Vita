"""Converts the small MASM subset of the decompilation's .asm units to a GNU assembler file (.intel_syntax).

It serves the assembly tests (spec M28-D6), where there is no MASM. The symbols are renamed from Microsoft's
mangling: a function ?Name@@Y... becomes orig_Name (the test declares it extern "C" with its convention), and a
global ?name@@3... becomes name, which is what clang calls a global variable on Linux, so the assembly and the C++
share the test's globals.

Usage: python3 masm_to_gas.py <in.asm> <out.s>
"""
import re
import sys

FUNCTION_SYMBOL = re.compile(r'\?(\w+)@@Y[\w@]+')
VARIABLE_SYMBOL = re.compile(r'\?(\w+)@@3[\w@]+')
HEX_NUMBER = re.compile(r'\b([0-9][0-9A-Fa-f]*)[hH]\b')
LABEL = re.compile(r'^(\w+):$')
DROPPED = re.compile(r'^(\.386|\.686p|\.mmx|\.xmm|assume\b|extern\b|end$)|\b(segment|ends)\b')


def rename(line):
    line = FUNCTION_SYMBOL.sub(r'orig_\1', line)
    line = VARIABLE_SYMBOL.sub(r'\1', line)
    return HEX_NUMBER.sub(r'0x\1', line)


def source_lines(text):
    """The lines without comments, blank lines or the fill macro's definition."""
    in_macro = False
    for raw in text.splitlines():
        line = raw.split(';', 1)[0].strip()
        if re.match(r'^\w+\s+macro\b', line):
            in_macro = True
        elif line == 'endm':
            in_macro = False
        elif line and not in_macro:
            yield line


def convert_procedure(name, body):
    """A MASM label is local to its procedure: each gets the procedure's name, as do the jumps to it."""
    labels = [match.group(1) for match in map(LABEL.match, body) if match]
    out = [f'{name}:']
    for line in body:
        for label in labels:
            line = re.sub(rf'\b{label}\b', f'{label}__{name}', line)
        out.append(line)
    return out


def convert(text):
    out = ['.intel_syntax noprefix', '.text', '.balign 16']
    procedure, body = None, []
    for line in source_lines(text):
        line = rename(line)
        if DROPPED.search(line):
            continue
        # gaps between code: the bytes are never run
        if re.match(r'^(fill\s+\d+|db\s+\d+\s+dup\b.*)$', line):
            line = '.balign 16'
        line = re.sub(r'^ALIGN\s+', '.balign ', line)
        line = re.sub(r'^public\s+', '.globl ', line)
        line = re.sub(r'^db\s+', '.byte ', line)
        line = re.sub(r'^dd\s+', '.long ', line)
        line = re.sub(r'\bshort\s+', '', line)
        if line.endswith(' proc near'):
            procedure, body = line.split()[0], []
        elif line.endswith(' endp'):
            out += convert_procedure(procedure, body)
            procedure = None
        elif procedure:
            body.append(line)
        else:
            out.append(line)
    out.append('.section .note.GNU-stack,"",@progbits')
    return '\n'.join(out) + '\n'


def main():
    with open(sys.argv[1], encoding='latin-1') as source:
        text = source.read()
    with open(sys.argv[2], 'w', encoding='ascii', newline='\n') as target:
        target.write(convert(text))


if __name__ == '__main__':
    main()
