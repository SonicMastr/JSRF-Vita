"""Writes the linker's aliases for the functions the original linker folded into one (spec M28).

The 2002 linker merged identical functions, and the decompilation's units call some of the merged ones by names
that no unit defines. JSRF/aliases.asm lists them as `ALIAS <name> = <the one that is defined>`, in Microsoft's
mangled names. Here the names are the Itanium ABI's, so each pair is found again by its qualified name
(`Class::Method`) among the game objects' symbols: the alias among the undefined ones, the target among the defined.

An alias is a second name for the same code, which is right only where the two signatures pass their arguments
alike on ARM. The pairs that do not (an integer parameter aliased to a float one: the hard-float convention passes
those in different registers) are listed in NEEDS_A_FUNCTION and get no alias, so they stay undefined until a
function is written for them.

Usage: python aliases.py <aliases.asm> <nm> <c++filt> <out.ld> <object files...>
"""
import re
import subprocess
import sys

# Alias names (qualified) whose target takes floats where the alias's callers pass integers, or the reverse.
NEEDS_A_FUNCTION = {
    'MissionManagerChildEB::AddCarToGroup',   # (id, 4 dwords) onto CStageObjectManager's (id, 2 ints, 2 floats)
}
# Names the C++ library or the platform layer defines here, not the game.
NOT_THE_GAMES = ('std::', 'RtlEnterCriticalSection', 'RtlInitializeCriticalSection', 'RtlLeaveCriticalSection')


def qualified(msvc):
    """`Class::Method` (or the plain name) of one of Microsoft's mangled names, as far as aliases.asm uses them."""
    if not msvc.startswith('?'):
        return msvc.lstrip('_').split('@')[0]          # a C name: _NoOp, __imp__Name@4
    body = msvc[1:]
    special = None
    if body.startswith('?0') or body.startswith('?1'):
        special, body = body[1], body[2:]
    scope = body.split('@@')[0].split('@')
    if special is not None:
        # ??0Class@Namespace@@: the constructor or destructor of the innermost name
        names = list(reversed(scope))
        return '::'.join(names + [('~' if special == '1' else '') + names[-1]])
    return '::'.join(reversed(scope))


def symbols(nm, filt, objects):
    """({qualified name: [mangled names]} of the undefined symbols, the same of the defined ones)."""
    listing = subprocess.run([nm, '-g', *objects], capture_output=True, text=True, check=True).stdout
    undefined, defined = set(), set()
    for line in listing.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undefined.add(parts[1])
        elif len(parts) == 3 and parts[1] in 'TtWwDdBbRrVv':
            defined.add(parts[2])
    undefined -= defined

    def by_name(mangled):
        names = sorted(mangled)
        plain = subprocess.run([filt], input='\n'.join(names), capture_output=True, text=True, check=True).stdout
        table = {}
        for symbol, text in zip(names, plain.splitlines()):
            table.setdefault(re.sub(r'\(.*', '', text), []).append(symbol)
        return table

    return by_name(undefined), by_name(defined)


def main():
    listing, nm, filt, out = sys.argv[1:5]
    undefined, defined = symbols(nm, filt, sys.argv[5:])
    lines, skipped = [], []
    for alias, target in re.findall(r'^ALIAS <([^>]+)> = <([^>]+)>', open(listing, encoding='latin-1').read(), re.M):
        name, target_name = qualified(alias), qualified(target)
        if name.startswith(NOT_THE_GAMES) or name in NEEDS_A_FUNCTION:
            skipped.append(name)
            continue
        wanted = undefined.get(name, [])
        if not wanted:
            continue   # no unit calls it by this name
        targets = defined.get(target_name, [])
        if len(targets) != 1:
            raise SystemExit(f'aliases: {name}: {len(targets)} definitions of {target_name}, expected 1')
        for symbol in wanted:
            lines.append(f'PROVIDE({symbol} = {targets[0]});   /* {name} is {target_name} */')
    with open(out, 'w', newline='\n') as file:
        file.write('/* Written by jet2/vita/aliases.py: the folded functions, each by the name that is defined. */\n')
        file.write('\n'.join(lines) + '\n')
    print(f'aliases: {len(lines)} written, {len(skipped)} left for the platform or a function of their own')


if __name__ == '__main__':
    main()
