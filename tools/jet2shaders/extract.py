#!/usr/bin/env python3
"""Reads what the shader generator needs from the user's clone of Jet2, at build time: the game's NV2A vertex
programs, the attribute mask each is drawn with, the game's pixel shader definitions, and the host's own fixed HLSL.

Nothing read here is written into the repository: the outputs derive from the game and from Jet2 (AGENTS rule 3; Jet2
has no licence).
"""
import re
import struct
from pathlib import Path

# The game's files that hold shaders.
SKIN_SHADERS = 'Jet2Decomp/src/JSRF/Effect/SkinShaders.cpp'
MESH_LISTS = 'Jet2Decomp/src/MUSASHI/MeshLists.cpp'
DEVICE = 'host/device.cpp'

# host/device.cpp: the shaders it writes itself (not from shaders.cpp) and compiles at run time, by the function that
# holds the literal. The HDR ones are left out (HDR is off on the Vita), and so is HostShrinkScene's pixel shader, whose
# place the port's own takes (PORT_SHADERS).
HOST_SHADERS = (
    ('shrink_vertex', 'extern "C" void HostShrinkScene', 'vertex'),
    ('drawover_vertex', 'static void DrawOver(', 'vertex'),
    ('scaledcopy_pixel', 'static void ScaledCopy(', 'pixel'),
)

# The port's own shaders that its edits give the host: (name, file of this repository, variable).
PORT_SHADERS = (
    ('shrinkblur_vertex', 'jet2/port/device/shrink_shader.h', 'kShrinkBlurVertex'),
    ('shrinkblur_pixel', 'jet2/port/device/shrink_shader.h', 'kShrinkBlurPixel'),
    ('boostpicture_vertex', 'jet2/port/device/boost_shader.h', 'kBoostPictureVertex'),
    ('boostpicture_pixel', 'jet2/port/device/boost_shader.h', 'kBoostPicturePixel'),
)
REPOSITORY = Path(__file__).resolve().parents[2]

# The programs a particle system's one draw takes (jet2/port/game/particle_batch.h): the progress programs of draw
# mode 4, one a row of g_progressLayouts, with the colour read from v5.
PARTICLE_PROGRAMS = ('g_progressProgram04', 'g_progressProgram14', 'g_progressProgram24', 'g_progressProgram34')
COLOUR_REGISTER = 5

VERTEX_FLOATS = 0x12     # the shadow volume's declaration format (MeshLists.cpp)
PIXEL_TAG = [0x50, 0x53, 0x42, 0x30]     # 'PSB0', then a D3DPIXELSHADERDEF of 60 words
PIXEL_WORDS = 60


class ExtractError(Exception):
    pass


def strip_comments(text):
    return re.sub(r'//[^\n]*', '', re.sub(r'/\*.*?\*/', '', text, flags=re.S))


def number(text):
    return int(text.strip(), 0)


def parse_arrays(source):
    """name -> values of every DWORD or BYTE array with its initializer."""
    arrays = {}
    for name, body in re.findall(r'\b(?:DWORD|BYTE)\s+(g_\w+)\s*\[\s*\d*\s*\]\s*=\s*\{([^{}]*)\}',
                                 strip_comments(source)):
        arrays[name] = [number(item) for item in body.split(',') if item.strip()]
    return arrays


def parse_pointer_tables(source):
    """name -> list (or list of rows) of array names, for `void * name[..]... = { &a, ... };`."""
    tables = {}
    text = strip_comments(source)
    for match in re.finditer(r'void\s*\*\s*(g_\w+)\s*(?:\[\s*\d*\s*\])+\s*=\s*\{', text):
        start = match.end() - 1
        depth, end = 0, None
        for index in range(start, len(text)):
            if text[index] == '{':
                depth += 1
            elif text[index] == '}':
                depth -= 1
                if depth == 0:
                    end = index
                    break
        if end is None:
            raise ExtractError('unclosed table %s' % match.group(1))
        body = text[start + 1:end]
        rows = re.findall(r'\{([^{}]*)\}', body)
        if rows:
            tables[match.group(1)] = [re.findall(r'&\s*(g_\w+)', row) for row in rows]
        else:
            tables[match.group(1)] = re.findall(r'&\s*(g_\w+)', body)
    return tables


CALL = re.compile(r'CreateVertexShader\s*\(\s*([^,]+?)\s*,\s*(?:\(\s*DWORD\s*\*\s*\))?\s*(g_\w+)((?:\[\w+\])*)\s*,')


def shader_uses(source):
    """(program array, layout format) for every CreateVertexShader call, its index variables expanded over the
    program table: a layout indexed by i takes the i-th of the layout table, as the first index of the program does."""
    arrays = parse_arrays(source)
    tables = parse_pointer_tables(source)
    uses = []
    for layout_text, name, indices_text in CALL.findall(strip_comments(source)):
        indices = re.findall(r'\[(\w+)\]', indices_text)
        layout_match = re.match(r'^(g_\w+)\[(\w+)\]$', layout_text)
        if name in tables:
            table = tables[name]
            entries = []
            if len(indices) == 2:
                for row, row_names in enumerate(table):
                    entries += [(entry, row) for entry in row_names]
            elif len(indices) == 1:
                entries = [(entry, index) for index, entry in enumerate(table)]
            else:
                raise ExtractError('call of table %s without an index' % name)
        else:
            entries = [(name, 0)]
        for program, row in entries:
            if layout_match:
                layout = arrays[layout_match.group(1)][row]
            else:
                layout = number(layout_text)
            uses.append((program, layout))
    return uses


def layout_mask(layout):
    """The attribute mask of the declaration the game builds for a flexible vertex format: it numbers the registers on
    from 0 (MUSASHI's WriteVertexDeclaration), one for each of position, up to two blend weight registers, normal,
    diffuse, specular and each texture coordinate set."""
    position = layout & 0xE
    packed_weights = bool(layout & 0x1000)    # the last weight as UBYTE4 takes a register of its own
    if position in (2, 4):
        registers = 1
    elif position == 6:
        registers = 2
    elif position in (8, 10, 12):
        registers = 3 if packed_weights else 2
    else:
        raise ExtractError('format %#x has no position' % layout)
    registers += bool(layout & 0x10) + bool(layout & 0x40) + bool(layout & 0x80)
    sets = (layout & 0xF00) >> 8
    if sets > 4:
        raise ExtractError('format %#x has %d texture sets' % (layout, sets))
    return (1 << (registers + sets)) - 1


def program_words(array):
    """A program array is a header word, whose top half is the instruction count, and four words an instruction."""
    length = array[0] >> 16
    if len(array) < 1 + 4 * length:
        raise ExtractError('program of %d instructions in %d words' % (length, len(array)))
    return array[1:1 + 4 * length]


def colour_from_vertex(words):
    """particle_batch.h's colour_from_vertex on a program's words without its header: the one instruction that writes
    oD0 from c[1] reads v5 instead. The fields are xemu's (libs/xshader of the main repository)."""
    patched, writers = list(words), 0
    for at in range(0, len(words), 4):
        d = words[at:at + 4]
        if not ((d[3] >> 12) & 15 and (d[3] >> 11) & 1) or (d[3] >> 3) & 15 != 3:    # 3 is oD0
            continue
        ilu, mac, constant = (d[1] >> 25) & 7, (d[1] >> 21) & 15, (d[1] >> 13) & 255
        a_mux, c_mux = (d[2] >> 26) & 3, (d[3] >> 28) & 3
        writers += 1
        leaves_v = mac == 0 or (mac in (1, 13) and a_mux != 2)    # the instruction's one input number is free
        if (writers > 1 or not (d[3] >> 2) & 1 or (d[3] >> 1) & 1 or ilu != 1 or c_mux != 3 or constant != 1 + 96
                or not leaves_v):
            raise ExtractError('the colour of a particle program is not one MOV of c[1] to oD0')
        patched[at + 1] = (d[1] & ~(15 << 9)) | COLOUR_REGISTER << 9
        patched[at + 3] = (d[3] & ~(3 << 28)) | 2 << 28
    if writers != 1:
        raise ExtractError('a particle program that writes no oD0')
    return patched


def particle_programs(arrays):
    """(mask, words, name) of the programs a particle system's one draw takes, from the game's arrays."""
    programs = []
    for row, name in enumerate(PARTICLE_PROGRAMS):
        if name in arrays:
            mask = layout_mask(arrays['g_progressLayouts'][row]) | 1 << COLOUR_REGISTER
            programs.append((mask, colour_from_vertex(program_words(arrays[name])), 'particle_' + name))
    return programs


def shadow_program(source):
    """The shadow volume program, a local array of CreateShadowVolumeShader, and the format it declares."""
    text = strip_comments(source)
    match = re.search(r'CreateShadowVolumeShader\s*\([^)]*\)\s*\{\s*DWORD\s+program\[\d+\]\s*=\s*\{([^{}]*)\};'
                      r'\s*return\s+\w+->CreateVertexShader\(\s*(0x[0-9A-Fa-f]+)', text)
    if not match:
        raise ExtractError('no shadow volume program in MeshLists.cpp')
    return [number(item) for item in match.group(1).split(',') if item.strip()], number(match.group(2))


def pixel_definition(array):
    if array[:4] != PIXEL_TAG or len(array) < 4 + 4 * PIXEL_WORDS:
        raise ExtractError('not a PSB0 pixel shader file (%d bytes)' % len(array))
    return list(struct.unpack('<%dI' % PIXEL_WORDS, bytes(array[4:4 + 4 * PIXEL_WORDS])))


ESCAPES = {'n': '\n', 't': '\t', '\\': '\\', '"': '"', "'": "'", '0': '\0'}


def string_literal_after(source, anchor, name):
    """The value of `static const char <name>[] = "..." "..." ;` in the function that starts with `anchor`."""
    start = source.find(anchor)
    if start < 0:
        raise ExtractError('no %r in the host source' % anchor)
    declaration = re.compile(r'static\s+const\s+char\s+%s\s*\[\s*\]\s*=' % name).search(source, start)
    if not declaration:
        raise ExtractError('no literal %s after %r' % (name, anchor))
    position, parts = declaration.end(), []
    while True:
        skipped = re.compile(r'(?:\s|//[^\n]*)*').match(source, position)
        position = skipped.end()
        if source[position] == ';':
            break
        literal = re.compile(r'"((?:[^"\\\n]|\\.)*)"').match(source, position)
        if not literal:
            raise ExtractError('literal %s after %r: unexpected %r' % (name, anchor, source[position:position + 20]))
        parts.append(re.sub(r'\\(.)', lambda m: ESCAPES[m.group(1)], literal.group(1)))
        position = literal.end()
    return ''.join(parts)


class Game:
    """What the clone's game sources give: vertex programs with their masks, and pixel definitions."""

    def __init__(self, jet2):
        jet2 = Path(jet2)
        skin = (jet2 / SKIN_SHADERS).read_text(encoding='utf-8')
        arrays = parse_arrays(skin)
        uses = shader_uses(skin)
        self.program_arrays = sorted(name for name in arrays if 'Program' in name and 'pixel' not in name)
        self.used_arrays = sorted({name for name, _ in uses})
        self.call_count = len(uses)
        unique = {}
        for name, layout in uses:
            unique.setdefault((tuple(program_words(arrays[name])), layout_mask(layout)), name)
        for mask, words, name in particle_programs(arrays):
            unique.setdefault((tuple(words), mask), name)
        program, layout = shadow_program((jet2 / MESH_LISTS).read_text(encoding='utf-8'))
        unique.setdefault((tuple(program_words(program)), layout_mask(layout)), 'shadow_volume')
        self.programs = [(mask, list(words), name) for (words, mask), name in unique.items()]
        self.pixel_definitions = [pixel_definition(arrays['g_pixelProgram%d' % index])
                                  for index in range(sum(1 for n in arrays if n.startswith('g_pixelProgram')))]


def host_shaders(jet2):
    """(name, HLSL) of the host's own shaders and of the port's that take the place of some."""
    source = (Path(jet2) / DEVICE).read_text(encoding='utf-8')
    return ([(name, string_literal_after(source, anchor, variable)) for name, anchor, variable in HOST_SHADERS] +
            port_shaders())


def port_shaders():
    """(name, HLSL) of the port's own shaders."""
    return [(name, string_literal_after((REPOSITORY / file).read_text(encoding='utf-8'), 'namespace jet2', variable))
            for name, file, variable in PORT_SHADERS]
