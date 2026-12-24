"""Where the linker puts the hot functions: those of a thread together, the hottest first.

A Cortex-A9 core has 32 KB of instruction cache in four ways, and a branch predictor that finds its entries by an
address's low bits. The Direct3D device thread's way through a draw is some 30 functions of 37 KB, but they came to lie
wherever their files did in 5 MB of code, so that they pushed each other out: 100 to 150 cache misses a draw and as many
wrong branch guesses, and a millisecond a frame more or less after any change that moved the code
(jet2.out/opt/device-results-2026-12-22.md, "code misses").

hot_functions.txt names them, a [thread] a part, as tools/razor/hot_functions.py wrote it from a CPU capture. It says
only where a function goes, not how it is compiled, so an old list does no harm: a name that is gone matches nothing,
and a new function lies with the rest. Every function is in a section of its own (SECTIONS), whose name is the
function's; ThinLTO adds .llvm.<number> to a static one that it made visible to another unit."""
import config

# The compiler's flag, and the same for libLTO's back end.
SECTIONS = '-ffunction-sections'
BACK_END_SECTIONS = b'-function-sections'
LIST = config.PORT / 'build' / 'hot_functions.txt'


def names(text):
    """The functions of the list, in its order, each once."""
    lines = (line.split('#')[0].strip() for line in text.splitlines())
    return list(dict.fromkeys(line for line in lines if line and not line.startswith('[')))


def ordering(functions):
    """The file for ld's --section-ordering-file: statements of a linker script that come before its own."""
    wanted = ''.join(f'    *(.text.{name} .text.{name}.llvm.*)\n' for name in functions)
    return f'/* Written by jet2/port/build/layout.py */\n.text : {{\n{wanted}}}\n'


def link_flags(folder):
    script = folder / 'hot_functions.ld'
    script.write_text(ordering(names(LIST.read_text(encoding='utf-8'))))
    return [f'-Wl,--section-ordering-file={script}']
