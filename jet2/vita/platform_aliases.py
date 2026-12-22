"""Binds the game's platform calls to the repository's libraries with linker aliases (spec M28-D7, D8).

The game and the decompiled XAPI call Direct3D, DirectSound, the input functions and the kernel by their C names
(`D3DDevice_Clear`, `NtCreateFile`). The libraries define the same functions in C++ namespaces
(`xd3d8::D3DDevice_Clear`, `xkrnl::NtCreateFile`) with `xmem::GuestPtr` parameters. With `xmem`'s base at 0 a
`GuestPtr` is one 32-bit value, which the ARM calling convention passes and returns exactly as it does a pointer,
so the C name can simply be a second name for the library's function: no code runs in between.

For every C name the game objects leave undefined, this looks for one function `<namespace>::<name>` in the
libraries and writes `PROVIDE(<name> = <mangled name>);`. A name with no such function is listed in the report
file: it needs something else (a C library function, a data symbol, a function not written yet).

Usage: python platform_aliases.py <nm> <c++filt> <out.ld> <unbound.txt> --game <objects...> --libs <archives...>
"""
import re
import subprocess
import sys

NAMESPACES = ('xd3d8', 'xdsound', 'xapi', 'xkrnl')


def listing(nm, files):
    """(undefined names, defined function names) of the object files and archives, mangled."""
    text = subprocess.run([nm, '-g', *files], capture_output=True, text=True, check=True).stdout
    undefined, defined = set(), set()
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undefined.add(parts[1])
        elif len(parts) == 3 and parts[1] in 'TtWw':
            defined.add(parts[2])
        elif len(parts) == 3 and parts[1] in 'DdBbRrVvC':
            defined.add(parts[2])   # data counts as defined for the game's own list
    return undefined, defined


def library_functions(nm, filt, archives):
    """{C name: [mangled names]} of the libraries' functions `<namespace>::<name>(...)`."""
    text = subprocess.run([nm, '-g', '--defined-only', *archives], capture_output=True, text=True, check=True).stdout
    mangled = sorted({parts[2] for parts in map(str.split, text.splitlines())
                      if len(parts) == 3 and parts[1] in 'TtWw' and parts[2].startswith('_Z')})
    plain = subprocess.run([filt], input='\n'.join(mangled), capture_output=True, text=True, check=True).stdout
    table = {}
    for symbol, name in zip(mangled, plain.splitlines()):
        match = re.fullmatch(r'(\w+)::(\w+)\(.*\)', name)
        if match and match.group(1) in NAMESPACES:
            table.setdefault(match.group(2), []).append(symbol)
    return table


def main():
    nm, filt, out, unbound_path = sys.argv[1:5]
    rest = sys.argv[5:]
    game = rest[rest.index('--game') + 1:rest.index('--libs')]
    libs = rest[rest.index('--libs') + 1:]
    undefined, defined = listing(nm, game)
    wanted = sorted(name for name in undefined - defined if not name.startswith('_Z'))
    functions = library_functions(nm, filt, libs)
    lines, unbound = [], []
    for name in wanted:
        targets = functions.get(name, [])
        if len(targets) == 1:
            lines.append(f'PROVIDE({name} = {targets[0]});')
        elif targets:
            raise SystemExit(f'platform aliases: {name} has {len(targets)} library functions: {targets}')
        else:
            unbound.append(name)
    with open(out, 'w', newline='\n') as file:
        file.write('/* Written by jet2/vita/platform_aliases.py: the platform calls, each bound to its library. */\n')
        file.write('\n'.join(lines) + '\n')
    with open(unbound_path, 'w', newline='\n') as file:
        file.write('\n'.join(unbound) + '\n')
    print(f'platform aliases: {len(lines)} bound, {len(unbound)} C names left (see {unbound_path})')


if __name__ == '__main__':
    main()
