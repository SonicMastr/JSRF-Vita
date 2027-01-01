#!/usr/bin/env python3
"""The one HLSL dialect Jet2 writes, turned into the Cg psp2cgc accepts (profiles sce_vp_psp2 and sce_fp_psp2).

This is not a general HLSL translator. It knows the constructs the generator of the user's clone uses, one rule per
construct, and refuses a source that still holds HLSL afterwards, so a new construct is noticed when it is first
compiled rather than as an odd compiler message.

References are to the Vita SDK reference, Graphics_Internals_Guide.md ("guide" below).

Rule list, in the order translate() applies them:

  rule_drop_repeated_saturate  (not in the reference) a texture stage that only saturates again removed (cost)
  rule_parallel_vertex         (not in the reference) vertex programs without dynamic flow control (guide 236-237)
  rule_screen_tail             (not in the reference) the position's viewport arithmetic as a multiply-add (cost)
  rule_tag_depth               (the picture) the painted tags a thousandth nearer than the wall they lie on
  rule_relative_reads          the address clamped where it is written, table[address + k] read directly (cost)
  rule_bounded_constant_read   a checked table[index] read loads at a clamped index
  rule_zero_product            the 0 x anything = 0 product as one vector test (cost)
  rule_drop_blur               (variant) texture reads without the blur taps
  rule_plain_reads             (variant) 2D reads of a pixel input without the texture scale (guide 307)
  ranges.py                    (not in the reference) saturates and clamps proven to do nothing removed (cost)
  rule_constant_blocks         cbuffer -> uniforms of user uniform buffer 0 (guide 5.6)
  rule_texture_declarations    Texture2D/TextureCube/Texture3D -> sampler on TEXUNIT (guide 5.6)
  rule_sampler_states          SamplerState declarations removed
  rule_sample_calls            .Sample/.SampleLevel -> tex2D/texCUBE/tex2Dlod (guide 5.1)
  rule_pixel_inputs            (pixel) only the inputs read are declared, at the width read (guide 1063-1075)
  rule_vertex_outputs          (vertex, variant) only the outputs of a word, at its widths (guide 848, 1063-1075)
  rule_position_semantic       SV_Position -> POSITION (vertex output) or WPOS (fragment input) (guide 5.5)
  rule_target_semantic         SV_Target -> COLOR0 (guide 5.5)
  rule_vertex_index            uint id : SV_VertexID -> unsigned int id : INDEX (guide 5.5)
  rule_unsigned_types          uint -> unsigned int
  rule_unroll                  [unroll] -> #pragma loop (unroll: always) (guide 5.8)
  rule_half_precision          (pixel, half) colour arithmetic in half4 (cost)
  rule_linear_fog              (not in the reference) the linear fog factor as one multiply-add (cost)
  rule_alpha_compare           (not in the reference) the alpha test as one compare with a uniform bound (cost)

What needs no rule, because psp2cgc takes it as HLSL writes it (checked with hand-written probes): struct inputs and
outputs with ATTRn, COLORn and TEXCOORDn semantics, mul() with float4x4 and a (float3x3) cast, (float4)(a < b),
scalar swizzles, a scalar assigned to a vector, clip(), discard, and saturate/lerp/frac/exp2/log2/rsqrt/round/reflect.
"""
import argparse
import re
import sys

import ranges

BLOCK_BYTES = '__bytes__'      # the key of block_layout() that holds the size of the whole block
ROW_BYTES = 16                 # every member of the blocks is made of 16-byte rows (float4, float4x4)


class TranslateError(Exception):
    """A construct this translator has no rule for; the text says which."""


class Translation:
    def __init__(self, cg, stage, attribute_mask, samplers, layout, outputs):
        self.cg = cg
        self.stage = stage                        # 'vertex' or 'pixel'
        self.attribute_mask = attribute_mask      # bit n: an ATTRn input
        self.samplers = samplers                  # name -> (unit, '2D' | 'CUBE' | '3D')
        self.layout = layout                      # member -> byte offset in uniform buffer 0
        self.outputs = outputs                    # the outputs word (below): what a pixel program reads, a vertex
                                                  # program writes


# ---------------------------------------------------------------------------------------------------------------
# Text helpers

def matching(text, start, opening, closing):
    """The index of the bracket that closes the one at `start`."""
    depth = 0
    for index in range(start, len(text)):
        if text[index] == opening:
            depth += 1
        elif text[index] == closing:
            depth -= 1
            if depth == 0:
                return index
    raise TranslateError('no %s closes the %s at %r' % (closing, opening, text[start:start + 40]))


def split_arguments(text):
    """The comma separated arguments of a call, without splitting inside brackets."""
    parts, depth, current = [], 0, ''
    for character in text:
        if character in '([{':
            depth += 1
        elif character in ')]}':
            depth -= 1
        if character == ',' and depth == 0:
            parts.append(current.strip())
            current = ''
        else:
            current += character
    parts.append(current.strip())
    return parts


def strip_comments(text):
    return re.sub(r'//[^\n]*', '', re.sub(r'/\*.*?\*/', '', text, flags=re.S))


def attribute_mask(source):
    mask = 0
    for number in re.findall(r':\s*ATTR(\d+)\b', source):
        mask |= 1 << int(number)
    return mask


def stage_of(source):
    return 'pixel' if re.search(r':\s*SV_Target\b', source) else 'vertex'


# ---------------------------------------------------------------------------------------------------------------
# Constant blocks (guide 5.6). A user-declared uniform buffer (BUFFER[n]) is never dead-stripped and is allocated in
# declaration order with float vectors on 8-byte boundaries, so float4, float4x4 and arrays of them sit at the same
# byte offsets as in the HLSL cbuffer: the run-time backend copies the host's constant structs unchanged. The vertex
# and fragment stages have their own buffer tables, so b0 (vertex) and b1 (pixel) both become BUFFER[0].

BLOCK = re.compile(r'cbuffer\s+\w+\s*:\s*register\s*\(\s*b\d+\s*\)\s*\{')
STRUCT = re.compile(r'struct\s+(\w+)\s*\{(.*?)\}\s*', re.S)
MEMBER = re.compile(r'^(?:(row_major|column_major)\s+)?(float4x4|float4|\w+)\s+(.+)$', re.S)
DECLARATOR = re.compile(r'^(\w+)\s*(?:\[\s*(\d+)\s*\])?$')


def block_bodies(source):
    """(start, end, body) of every cbuffer, `end` past the closing brace and its semicolon."""
    found = []
    for match in BLOCK.finditer(source):
        opening = match.end() - 1
        closing = matching(source, opening, '{', '}')
        end = closing + 1
        while end < len(source) and source[end] in ' \t':
            end += 1
        if end < len(source) and source[end] == ';':
            end += 1
        found.append((match.start(), end, source[opening + 1:closing]))
    return found


def parse_block(body):
    """The members of a cbuffer's body as (structs, members): structs maps a name to its text and member names,
    members is a list of (major, type, name, count or None) in declaration order."""
    body = strip_comments(body)
    structs, members = {}, []

    def add(type_text, major, declarators):
        for declarator in split_arguments(declarators):
            found = DECLARATOR.match(declarator)
            if not found:
                raise TranslateError('constant block member %r' % declarator)
            members.append((major, type_text, found.group(1), int(found.group(2)) if found.group(2) else None))

    position = 0
    while position < len(body):
        struct = re.compile(r'\s*struct\s+(\w+)\s*\{').match(body, position)
        if struct:
            closing = matching(body, struct.end() - 1, '{', '}')
            name = struct.group(1)
            inner = body[struct.end():closing]
            fields = []
            for line in inner.split(';'):
                if line.strip():
                    kind, _, names = line.strip().partition(' ')
                    if kind != 'float4':
                        raise TranslateError('struct %s has a %s field: only float4 keeps the layout' % (name, kind))
                    fields += [field.strip() for field in names.split(',')]
            structs[name] = (body[struct.start():closing + 1].strip(), fields)
            semicolon = body.index(';', closing)
            add(name, None, body[closing + 1:semicolon].strip())
            position = semicolon + 1
            continue
        semicolon = body.find(';', position)
        if semicolon < 0:
            if body[position:].strip():
                raise TranslateError('constant block text %r' % body[position:].strip()[:60])
            break
        line = body[position:semicolon].strip()
        position = semicolon + 1
        if not line:
            continue
        found = MEMBER.match(line)
        if not found:
            raise TranslateError('constant block member %r' % line)
        add(found.group(2), found.group(1), found.group(3))
    return structs, members


def block_layout(source):
    """The byte offset of every member of the source's cbuffers under HLSL's packing rules, which the dialect keeps
    simple: each member is made of whole 16-byte rows. Struct members also appear as name[i].field."""
    layout = {}
    offset = 0
    for _, _, body in block_bodies(source):
        structs, members = parse_block(body)
        for _, kind, name, count in members:
            layout[name] = offset
            elements = count if count is not None else 1
            if kind == 'float4':
                offset += ROW_BYTES * elements
            elif kind == 'float4x4':
                offset += 4 * ROW_BYTES * elements
            elif kind in structs:
                _, fields = structs[kind]
                for element in range(elements):
                    for field in fields:
                        label = '%s[%d].%s' % (name, element, field) if count is not None else '%s.%s' % (name, field)
                        layout[label] = offset
                        offset += ROW_BYTES
            else:
                raise TranslateError('%s is a %s: only float4, float4x4 and float4 structs keep the layout'
                                     % (name, kind))
    layout[BLOCK_BYTES] = offset
    return layout


def rule_constant_blocks(source):
    """cbuffer members -> `uniform ... : BUFFER[0];`; a struct declared inside moves in front of them."""
    for start, end, body in reversed(block_bodies(source)):
        structs, members = parse_block(body)
        lines = [text + ';' for text, _ in structs.values()]
        for major, kind, name, count in members:
            array = '' if count is None else '[%d]' % count
            prefix = major + ' ' if major else ''
            lines.append('uniform %s%s %s%s : BUFFER[0];' % (prefix, kind, name, array))
        source = source[:start] + '\n'.join(lines) + '\n' + source[end:]
    return source


# ---------------------------------------------------------------------------------------------------------------
# Textures and sampling

TEXTURE = re.compile(r'Texture(2D|Cube|3D)\s+(\w+)\s*:\s*register\s*\(\s*t(\d+)\s*\)\s*;')
SAMPLER_STATE = re.compile(r'SamplerState\s+\w+\s*(?::\s*register\s*\(\s*s\d+\s*\)\s*)?;[ \t]*\n?')
SAMPLE = re.compile(r'\b(\w+)\s*\.\s*(SampleLevel|Sample)\s*\(')


def rule_texture_declarations(source):
    """Texture2D -> sampler2D and TextureCube -> samplerCUBE on the TEXUNIT of the t register. libgxm has no volume
    textures (renderer design 2.2), so a Texture3D becomes a sampler2D and the backend binds slice 0."""
    samplers = {}

    def replace(match):
        kind, name, unit = match.group(1), match.group(2), int(match.group(3))
        samplers[name] = (unit, {'2D': '2D', 'Cube': 'CUBE', '3D': '3D'}[kind])
        return 'uniform %s %s : TEXUNIT%d;' % ('samplerCUBE' if kind == 'Cube' else 'sampler2D', name, unit)

    return TEXTURE.sub(replace, source), samplers


def rule_sampler_states(source):
    """A Cg sampler is the texture and its filter state together: libgxm keeps the state in the texture."""
    return SAMPLER_STATE.sub('', source)


def rule_sample_calls(source, samplers):
    """t.Sample(s, uv) -> tex2D/texCUBE(t, uv); t.SampleLevel(s, uv, l) -> tex2Dlod(t, float4(uv, 0, l))."""
    while True:
        match = SAMPLE.search(source)
        if not match:
            return source
        name, method = match.group(1), match.group(2)
        if name not in samplers:
            raise TranslateError('%s.%s of a texture that has no declaration' % (name, method))
        kind = samplers[name][1]
        opening = match.end() - 1
        closing = matching(source, opening, '(', ')')
        arguments = split_arguments(source[opening + 1:closing])
        if method == 'Sample' and len(arguments) == 2:
            coordinate = arguments[1]
            if kind == 'CUBE':
                call = 'texCUBE(%s, %s)' % (name, coordinate)
            elif kind == '3D':
                call = 'tex2D(%s, (%s).xy)' % (name, coordinate)
            else:
                call = 'tex2D(%s, %s)' % (name, coordinate)
        elif method == 'SampleLevel' and len(arguments) == 3 and kind == '2D':
            call = 'tex2Dlod(%s, float4(%s, 0, %s))' % (name, arguments[1], arguments[2])
        else:
            raise TranslateError('%s.%s(%s) on a %s texture' % (name, method, ', '.join(arguments), kind))
        source = source[:match.start()] + call + source[closing + 1:]


# ---------------------------------------------------------------------------------------------------------------
# Semantics and types

def rule_position_semantic(source, stage):
    """SV_Position is the clip position a vertex program writes (POSITION) and the window position a fragment program
    reads (WPOS, guide 5.5). The fragment programs of the dialect never read it, so the compiler drops it."""
    return re.sub(r'\bSV_Position\b', 'POSITION' if stage == 'vertex' else 'WPOS', source)


def rule_target_semantic(source):
    return re.sub(r'\bSV_Target\b', 'COLOR0', source)


def rule_vertex_index(source):
    """The index of the vertex, an integer the hardware supplies with no stream (guide 5.5, special semantic INDEX)."""
    return re.sub(r'\buint\s+(\w+)\s*:\s*SV_VertexID\b', r'unsigned int \1 : INDEX', source)


def rule_unsigned_types(source):
    return re.sub(r'\buint([234]?)\b', r'unsigned int\1', source)


def rule_unroll(source):
    """[unroll] on a for -> the pragma that says it (guide 5.8), on the line before."""
    return re.sub(r'^([ \t]*)\[unroll\][ \t]*(for\b)', r'\1#pragma loop (unroll: always)\n\1\2', source, flags=re.M)


# ---------------------------------------------------------------------------------------------------------------
# What the NV2A rules cost. The vertex programs keep two of them in helper functions, and on the SGX those helpers
# were most of the program: the worst one measured 1306 cycles a vertex with them as written and 243 with the two
# rules below (psp2shaderperf).
#
# The helpers are found by what their bodies do, not by their names or their wording.

FUNCTION = re.compile(r'\bfloat4\s+(\w+)\s*\(([^()]*)\)\s*\{')


def functions(source):
    """(name, parameters, match, closing brace) of every function that returns a float4. parameters is a list of
    (type, name)."""
    for match in FUNCTION.finditer(source):
        parameters = [tuple(item.split()) for item in match.group(2).split(',') if len(item.split()) == 2]
        yield match.group(1), parameters, match, matching(source, match.end() - 1, '{', '}')


def checked_read(source):
    """(function name, index parameter, array, last index, match, closing) of the function that reads an array at its
    int parameter after comparing it with the last index, or None."""
    for name, parameters, match, closing in functions(source):
        if len(parameters) != 1 or parameters[0][0] != 'int':
            continue
        index, body = parameters[0][1], source[match.end():closing]
        last = re.search(r'\b%s\s*>\s*(\d+)' % index, body)
        array = re.search(r'\b(\w+)\s*\[\s*%s\s*\]' % index, body)
        if last and array:
            return name, index, array.group(1), int(last.group(1)), match, closing
    return None


def rule_bounded_constant_read(source):
    """A vector select evaluates both sides in Cg, so `out of range ? 0 : table[index]` loads table[index] even when
    the index is out of range, and past the end of the block that load can reach unmapped memory. Load at the clamped
    index and select afterwards. (psp2cgc has no int clamp: D5476, ambiguous overloads.)"""
    found = checked_read(source)
    if not found:
        return source
    _, index, array, last, match, closing = found
    body = (' float4 loaded = %s[%s < 0 ? 0 : (%s > %d ? %d : %s)]; '
            'return (%s < 0 || %s > %d) ? float4(0,0,0,0) : loaded; '
            % (array, index, index, last, last, index, index, index, last))
    return source[:match.end()] + body + source[closing:]


def rule_relative_reads(source, branchless=True):
    """Every table[address + k] read through the checked function compares its own index and selects. Instead, clamp the
    address once where it is written, to the range that keeps every address + k inside the table, and read the table
    directly. A read that was in range reads the same register; one that was out of range reads the nearest register
    instead of zero. A source with a read or a write of another shape keeps its checks. branchless=False writes the
    clamp as it was before M29b (translate's reference)."""
    found = checked_read(source)
    if not found:
        return source
    name, _, array, last, _, _ = found
    calls = len(re.findall(r'\b%s\s*\((?!\s*int\b)' % name, source))
    reads = re.compile(r'\b%s\s*\(\s*(\d+)\s*\+\s*(\w+)\s*\)' % name)
    matched = reads.findall(source)
    addresses = {address for _, address in matched}
    if not matched or len(matched) != calls or len(addresses) != 1:
        return source
    address = addresses.pop()
    offsets = [int(offset) for offset, _ in matched]
    low, high = -min(offsets), last - max(offsets)
    write = re.compile(r'(?<![\w.])%s\s*=(?!=)\s*' % address)
    floored = re.compile(r'\(int\)\s*floor\s*\(')
    writes = [m for m in write.finditer(source) if not source.startswith('0;', m.end())]
    if low > high or not all(floored.match(source, m.end()) for m in writes):
        return source
    for found_write in reversed(writes):
        opening = floored.match(source, found_write.end())
        closing = matching(source, opening.end() - 1, '(', ')')
        value = source[opening.end():closing]
        # Comparisons, not clamp(): they are false for a NaN, which so takes the low end. Two locals, because psp2cgc
        # builds the nested selects as a branch, and a program with one runs per instance.
        if branchless:
            statement = ('{ float address = floor(%s); float top = min(address, %.1f); '
                         'float pick = address >= %.1f ? top : %.1f; %s = (int)pick; }'
                         % (value, high, low, low, address))
        else:
            statement = ('{ float address = floor(%s); %s = (int)(address >= %.1f ? (address <= %.1f ? address : %.1f) '
                         ': %.1f); }' % (value, address, low, high, high, low))
        end = source.index(';', closing) + 1
        source = source[:found_write.start()] + statement + source[end:]
    return reads.sub(r'%s[\1 + %s]' % (array, address), source)


INSTRUCTION = re.compile(r'\t\{\r?\n(.*?)\r?\n\t\}', re.S)
OPERANDS = re.compile(r'float4 A = \(([^)]*)\), B = \(([^)]*)\), C = \(([^)]*)\);')


def can_make_infinity(source):
    """Whether a vertex program could put an infinity or NaN into a MUL, where the NV2A's 0 x anything = 0 differs from
    the plain product. Attributes and constants are finite game data, and sums and products of a few of them stay far
    below a float's range; RCC is clamped to 1.9e19. What is left: EXP, LOG and LIT (unbounded), RCP, and RSQ, whose
    1e38 for 0 overflows when multiplied by more than 3.4. RSQ is allowed only as a normalise: the input is v.v of a
    register v and the result is only multiplied by that same v, so a 1e38 meets a zero (or vanishingly small) vector
    and the product stays finite. Every block of the translation is `A, B, C` operands, then M (the MAC) and L (the ILU)
    and writes of them."""
    at = source.find('V2P main')
    if at < 0:
        return True
    main = source[at:]
    if re.search(r'\b(?:Rcp|Expp|Logp|Lit)\(', main):
        return True
    blocks = [m.group(1) for m in INSTRUCTION.finditer(main)]

    def register(operand):
        return operand.lstrip('-').split('.')[0]

    for index, block in enumerate(blocks):
        if 'Rsq(' not in block:
            continue
        written = re.search(r'\b(r\d+)\.([xyzw]+) = L\.', block)
        operands = OPERANDS.search(block)
        if not written or not operands:
            return True
        result, source_register = written.group(1), register(operands.group(3))
        dotted = None
        for earlier in range(index - 1, -1, -1):
            if re.search(r'\b%s\.[xyzw]+ = [ML]\.' % source_register, blocks[earlier]):
                made = OPERANDS.search(blocks[earlier])
                if (made and re.search(r'float4 M = dot\(A(?:\.xyz)?, B(?:\.xyz)?\)\.xxxx;', blocks[earlier])
                        and made.group(1) == made.group(2) and not made.group(1).startswith('-')):
                    dotted = register(made.group(1))
                break
        if dotted is None:
            return True
        written_dotted = False
        for later in blocks[index + 1:]:
            used = OPERANDS.search(later)
            if used and any(register(o) == result for o in used.groups()):
                a, b = register(used.group(1)), register(used.group(2))
                normalise = 'float4 M = Mul(A, B);' in later and {a, b} == {result, dotted}
                if written_dotted or not normalise:
                    return True
            if re.search(r'\b%s\.[xyzw]+ = [ML]\.' % result, later):
                break
            written_dotted = written_dotted or bool(re.search(r'\b%s\.[xyzw]+ = [ML]\.' % dotted, later))
        # the result must not reach an output unmultiplied
        if re.search(r'\bo[A-Z]\w*\.[xyzw]+ = L\.', block):
            return True
    return False


def rule_zero_product(source):
    """The NV2A has 0 x anything = 0, infinity included, which a helper says with a test a component; the smaller of
    the two magnitudes is 0 exactly when either operand is, so one vector test says the same."""
    for _, parameters, match, closing in functions(source):
        if [kind for kind, _ in parameters] != ['float4', 'float4']:
            continue
        a, b = parameters[0][1], parameters[1][1]
        if not re.search(r'\b%s\.x\s*==\s*0\s*\|\|\s*%s\.x\s*==\s*0' % (a, b), source[match.end():closing]):
            continue
        if can_make_infinity(source):
            body = (' float4 smallest = min(abs(%s), abs(%s)); return (smallest == 0) ? float4(0,0,0,0) : %s * %s; '
                    % (a, b, a, b))
        else:
            body = ' return %s * %s; ' % (a, b)
        return source[:match.end()] + body + source[closing:]
    return source


# ---------------------------------------------------------------------------------------------------------------
# The variant without blur

def blurred_functions(source):
    """(match, closing, sample) of every function that takes one sample of its float2, returns it when the blur step it
    read from textureScale is 0, and otherwise goes on to more taps. sample is the text of that first sample."""
    for _, parameters, match, closing in functions(source):
        if len(parameters) != 1 or parameters[0][0] != 'float2':
            continue
        body, at = source[match.end():closing], parameters[0][1]
        step = re.search(r'\bfloat2\s+(\w+)\s*=\s*textureScale\s*\[\s*\d\s*\]\s*\.zw\s*;', body)
        first = re.search(r'\bfloat4\s+(\w+)\s*=\s*(\w+\.Sample\s*\(\s*\w+\s*,\s*%s\s*\))\s*;' % at, body)
        if step and first and re.search(r'\bif\s*\(\s*%s\.x\s*==\s*0\s*\)\s*return\s+%s\s*;'
                                        % (step.group(1), first.group(1)), body):
            yield match, closing, first.group(2)


def has_blur(source):
    return any(True for _ in blurred_functions(source))


def rule_drop_blur(source):
    """The blur taps are taken only when the block's textureScale[n].zw is not 0, which the host knows at draw time.
    Their conditional reads and temporaries cost even when not taken, so the bank also holds a variant of each such
    program that is a single sample, and the backend picks it when no stage blurs."""
    for match, closing, sample in reversed(list(blurred_functions(source))):
        source = source[:match.end()] + ' return %s; ' % sample + source[closing:]
    return source


# The alpha test as Jet2's PixelSource writes it, for the two comparisons the device can prove never fail (a > r and
# a >= r, jet2/port/gxm/alpha.h).
ALPHA_TEST = re.compile(r'\t\{\r?\n\t\tint a = \(int\)round\(saturate\(result\.a\) \* 255\), r = \(int\)alphaReference\.x;\r?\n'
                        r'\t\tif \(!\(a >=? r\)\) discard;\r?\n\t\}\r?\n')


def has_alpha_test(source):
    return ALPHA_TEST.search(source) is not None


def rule_drop_alpha_test(source):
    """A program that can discard keeps the ISP from removing hidden surfaces, and the game leaves the alpha test on for
    draws where it cannot fail; the bank holds a variant without it for the device to pick then."""
    return ALPHA_TEST.sub('', source)


# The alpha test with any of the generator's compare functions (Jet2 host/shaders.cpp, tests[]: "false", "a < r",
# "a == r", "a <= r", "a > r", "a != r", "a >= r", "true"). "false" and "true" compare nothing and stay as written.
# ranges.py may have taken the saturate off an alpha it proved to be in [0, 1], or left a min or a max of it.
ALPHA_COMPARE = re.compile(
    r'\t\{\r?\n\t\tint a = \(int\)round\((saturate\(result\.a\)|\(result\.a\)|min\(result\.a, 1\)|max\(result\.a, 0\))'
    r' \* 255\), r = \(int\)alphaReference\.x;\r?\n'
    r'\t\tif \(!\(a (<=?|==|!=|>=?) r\)\) discard;\r?\n\t\}\r?\n')

# For each compare function: the bounds it needs, as (name, sign of the half), and when the fragment is discarded.
# The integer a = round(saturate(x) * 255) is r or more exactly when x >= (r - 0.5) / 255, and more than r exactly
# when x >= (r + 0.5) / 255, so every test is one or two compares of x with such a bound.
ALPHA_DISCARD = {
    '>': ((('bound', '+'),), '{a} < bound'),
    '>=': ((('bound', '-'),), '{a} < bound'),
    '<': ((('bound', '-'),), '{a} >= bound'),
    '<=': ((('bound', '+'),), '{a} >= bound'),
    '==': ((('low', '-'), ('high', '+')), '!({a} >= low && {a} < high)'),
    '!=': ((('low', '-'), ('high', '+')), '{a} >= low && {a} < high'),
}


def alpha_bound(name, sign, halved):
    """The declaration of the bound (alphaReference.x +- 0.5) / 255, worked out from the uniform alone so that the
    compiler puts it in the secondary program, once a draw.

    A halved program compares in halves, and the bound must be the smallest half not under the exact one (rounded to
    the nearest half, (0 + 0.5) / 255 goes down, and an alpha of exactly that half would pass a test it fails). So
    the float's bits are rounded up to a fraction of 10 bits: no conversion's rounding mode is left to matter. The
    0x1FF0 (15 units in the last place short of the 0x1FFF of a full round up) keeps a quotient computed a few units
    above a half (r = 127, whose bound is 0.5) from going up to the next one; every other bound is at least 32 units
    above the half below it. max() makes the conversion to half; -1 holds nothing back, and must not: an alpha of
    1 - an interpolated colour may be a few units under 0 (ranges.py), and with r = 0 it passes `>=` as 0 does.
    A float program compares in floats and takes the bound a few units low instead (0.999998 of it), so that r = 127
    keeps an alpha of exactly 0.5; no half lies that close under another bound."""
    value = '(alphaReference.x %s 0.5) / 255' % sign
    if halved:
        value = 'max((half)intBitsToFloat((floatToRawIntBits(%s) + 0x1FF0) & ~0x1FFF), (half)-1)' % value
    else:
        value += ' * 0.999998'
    return '\t\t%s %s = %s;\n' % ('half' if halved else 'float', name, value)


def rule_alpha_compare(source, halves=True):
    """The generator rounds alpha to an integer and compares integers, which psp2cgc builds as a chain of conversions
    (the title's main pixel program: 41 cycles as written). The integers are not needed: the test is one compare of
    result.a with a bound made from alphaReference.x, a whole number from 0 to 255 (Jet2 host/device.cpp:3205 writes
    (float)(rs[RS_ALPHAREF] & 255)). The proof is for numbers: only a NaN alpha, which no finite combiner input makes,
    could differ. Applied after rule_half_precision, whose half4 main says which kind of compare the program has.

    halves=False keeps a float compare in a halved program: a program with the blur taps computes nothing of this in
    its secondary program, so the bound's bits would be rounded for every pixel, and the float compare is cheaper."""
    halved = halves and 'half4 main(' in source

    def compare(match):
        bounds, discard = ALPHA_DISCARD[match.group(2)]
        alpha = 'result.a' if match.group(1) == '(result.a)' else match.group(1)
        return ('\t{\n' + ''.join(alpha_bound(name, sign, halved) for name, sign in bounds)
                + '\t\tif (%s) discard;\n\t}\n' % discard.format(a=alpha))
    return ALPHA_COMPARE.sub(compare, source)


# ---------------------------------------------------------------------------------------------------------------
# The end of a transforming vertex program: clip space to the target's

# As Jet2 host/shaders.cpp writes it in every transforming ff program. The two depth lines between are kept.
SCREEN_TAIL = re.compile(
    r'\tfloat sx = clip\.x \* screenView\.z \* 0\.5 \+ clip\.w \* \(screenView\.x \+ screenView\.z \* 0\.5\);\r?\n'
    r'\tfloat sy = -clip\.y \* screenView\.w \* 0\.5 \+ clip\.w \* \(screenView\.y \+ screenView\.w \* 0\.5\);\r?\n'
    r'\tfloat cx = sx \* screen\.x - clip\.w;\r?\n'
    r'\tfloat cy = clip\.w - sy \* screen\.y;\r?\n'
    r'(?P<depth>(?:\t//[^\n]*\n)*\tfloat zr = [^\n]*\n\tfloat z = [^\n]*\n)'
    r'\to\.pos = float4\(cx \* screen\.z \+ screen\.w \* clip\.w, cy, z, clip\.w\);\r?\n')

# The same for a game's vertex program, whose position r12 is in window coordinates (Jet2 host/shaders.cpp).
PROGRAM_TAIL = re.compile(
    r'\tfloat2 ndc = float2\(r12\.x \* screen\.x - 1 \+ depthRange\.z, 1 - r12\.y \* screen\.y - depthRange\.w\);\r?\n'
    r'(?P<depth>(?:\t[^\n]*\n)*?)'
    r'\to\.pos = float4\(\(ndc\.x \* screen\.z \+ screen\.w\) \* w, ndc\.y \* w, zr \+ reverse\.w \* w, w\);\r?\n')

FOLDED_PROGRAM = (
    '\tfloat2 screenScale = float2(screen.x * screen.z, -screen.y);\n'
    '\tfloat2 screenShift = float2((depthRange.z - 1) * screen.z + screen.w, 1 - depthRange.w);\n'
    '%s'
    '\to.pos = float4((r12.xy * screenScale + screenShift) * w, zr + reverse.w * w, w);\n')

# The four numbers as one float4, or as two float2: the same arithmetic on the same values, packed for the compiler.
FOLDED_SCREEN = {
    False: ('\tfloat2 screenScale = float2(%(sx)s, %(sy)s);\n\tfloat2 screenShift = float2(%(tx)s,\n\t\t%(ty)s);\n',
            'clip.xy * screenScale + clip.w * screenShift'),
    True: ('\tfloat4 screenTail = float4(%(sx)s, %(sy)s,\n\t\t%(tx)s,\n\t\t%(ty)s);\n',
           'clip.xy * screenTail.xy + clip.w * screenTail.zw'),
}
SCREEN_NUMBERS = {'sx': 'screenView.z * 0.5 * screen.x * screen.z', 'sy': 'screenView.w * 0.5 * screen.y',
                  'tx': '((screenView.x + screenView.z * 0.5) * screen.x - 1) * screen.z + screen.w',
                  'ty': '1 - (screenView.y + screenView.w * 0.5) * screen.y'}


def packed_in_one(source):
    """Whether the float4 is the cheaper packing. A lit program's secondary program is full, and what the compiler
    still takes into it depends on the packing. Measured on every program of the bank: the float4 is cheaper (never
    dearer) where the first light is directional (it reads no position) and there are three lights or more, or two
    with specular; the two float2 are everywhere else."""
    body = source[source.find(' main('):]   # not the declaration of the array of lights
    lights = len(set(re.findall(r'\blights\[(\d+)\]\.', body)))
    directional = 'lights[0].position' not in body
    return directional and (lights >= 3 or (lights == 2 and '.specular' in body))


def fold_program_tail(source):
    """A game vertex program's x and y: (r12.xy * scale + shift) * w, with scale and shift from uniforms."""
    match = PROGRAM_TAIL.search(source)
    if match is None or re.search(r'\bndc\b', source[:match.start()] + match.group('depth') + source[match.end():]):
        return source
    return source[:match.start()] + FOLDED_PROGRAM % match.group('depth') + source[match.end():]


def rule_screen_tail(source):
    """x and y of the position are linear in clip.xy and clip.w with coefficients made of uniforms, so those are
    worked out in the secondary program and each vertex does one multiply-add. z keeps its own expression: the game's
    vertex programs work out theirs the same way (as Jet2 writes both), and two programs drawing one surface must give
    it the same depth. A program that reads sx, sy, cx or cy anywhere else stays as it is."""
    source = fold_program_tail(source)
    match = SCREEN_TAIL.search(source)
    if match is None or re.search(r'\b(sx|sy|cx|cy)\b', source[:match.start()] + source[match.end():]):
        return source
    declarations, position = FOLDED_SCREEN[packed_in_one(source)]
    folded = ('\t// the guest viewport inside the whole target, then the widescreen scale about its centre: a scale and '
              'a shift\n' + declarations % SCREEN_NUMBERS + match.group('depth')
              + '\to.pos = float4(%s, z, clip.w);\n' % position)
    return source[:match.start()] + folded + source[match.end():]


# ---------------------------------------------------------------------------------------------------------------
# The depth of the painted tags

# Only the program that draws the painted tags reads a row of c[22] to c[31] by the vertex (96 is c[0]): which of its
# pictures each part of a tag shows, as the game's batch draw sets them for the ten parts.
TAG_ROWS = 'Constant(118 + a0)'
TAG_DEPTH = 'zr + reverse.w * w'


def rule_tag_depth(source):
    """A tag's paint lies on its wall, so near it that from far away the wall's triangles won over some of the paint's:
    parts of a tag were missing and flickered as the camera moved (seen on the Vita at Shibuya Terminal). The depth is
    about 1 / distance, so a factor of 1.001 puts the paint a thousandth of its distance nearer: a tenth of a unit at a
    hundred units, which is less than anything that stands in front of a wall."""
    if TAG_ROWS not in source:
        return source
    if source.count(TAG_DEPTH) != 1:
        raise TranslateError("the tags' program ends another way than its depth rule knows")
    return source.replace(TAG_DEPTH, 'zr * 1.001 + reverse.w * w')


# ---------------------------------------------------------------------------------------------------------------
# The linear fog factor

# As Jet2 host/shaders.cpp writes it (FOGTABLEMODE 3): alphaReference.y and .z are the fog's start and end.
LINEAR_FOG = re.compile(r'(float|half) fogFactor = saturate\(\(alphaReference\.z - i\.fog\)'
                        r' / \(alphaReference\.z - alphaReference\.y\)\);')


def rule_linear_fog(source):
    """(end - fog) / (end - start) as one multiply-add of the fog distance: fog * -k + end * k, k = 1 / (end - start)
    and end * k made in the secondary program.

    start == end would make k infinite and the multiply-add NaN, where the division gave a step (1 before the end, 0
    after). min() holds k at 2^64, a power of two: both products are then exact, their sum has the sign of end - fog
    and saturates to the same step. The result differs from the division's only by rounding, a few units in the last
    place of end / (end - start).

    Not for a program with the blur taps, which works the scale out for every pixel (rule_alpha_compare)."""
    def mad(match):
        return ('float fogScale = min(1 / (alphaReference.z - alphaReference.y), 18446744073709551616.0);\n'
                '\t%s fogFactor = saturate(i.fog * -fogScale + alphaReference.z * fogScale);' % match.group(1))
    return LINEAR_FOG.sub(mad, source)


# ---------------------------------------------------------------------------------------------------------------
# Texture stages that change nothing

# One stage of the texture-stage path (Jet2 host/shaders.cpp TextureStages): its saturated result goes to current or to
# temporary.
STAGE_BLOCK = re.compile(
    r'\t\{\r?\n\t\tfloat4 colour = [^\n]*;\r?\n\t\tfloat4 alpha = [^\n]*;\r?\n'
    r'\t\t(current|temporary) = saturate\(float4\(colour\.rgb, alpha\.a\)\);\r?\n\t\}\r?\n')
# The stage that only passes current through.
PASSED_THROUGH = re.compile(
    r'\t\{\r?\n\t\tfloat4 colour = current;\r?\n\t\tfloat4 alpha = current;\r?\n'
    r'\t\tcurrent = saturate\(float4\(colour\.rgb, alpha\.a\)\);\r?\n\t\}\r?\n')


def rule_drop_repeated_saturate(source):
    """A stage that passes current through saturates it and does nothing else, and saturating a saturated value gives
    the same value: once an earlier stage has written current, such a stage is removed (176 of the 504 compiled
    texture-stage programs have one, 4 to 6 cycles each). The first saturation of a chain stays: current starts as the
    diffuse colour, which nothing has saturated."""
    saturated = False

    def stage(match):
        nonlocal saturated
        if saturated and PASSED_THROUGH.fullmatch(match.group(0)):
            return ''
        saturated = saturated or match.group(1) == 'current'
        return match.group(0)

    return STAGE_BLOCK.sub(stage, source)


# ---------------------------------------------------------------------------------------------------------------
# Vertex programs without dynamic flow control. A program with it runs per instance, one vertex a thread, where the
# parallel mode runs up to four (Graphics Internals Guide, lines 236-237). psp2cgc builds some ternaries and ifs of the
# generator's vertex programs as branches: each is rewritten so that both sides are computed into locals and one is
# selected, or assigned under a predicate. Only the chosen side is written, so a NaN or an infinity on the other side
# cannot reach the result; lerp, step or a 0/1 factor would let it. build_bank.py fails a build that still has a
# per-instance vertex program, so a construct these patterns miss is noticed there.

# A reciprocal with its zero case and then a sign-keeping clamp in two ternaries (the generator's RCC), by its shape.
SIGNED_CLAMP = re.compile(
    r'float (?P<name>\w+) = (?P<x>\w+) == 0 \? (?P<zero>[^:;]+) : 1\.0 / (?P=x);\s*'
    r'return (?P=name) > 0 \? (?P<above>clamp\([^;]*?\)) : (?P<below>clamp\([^;]*?\));')
# A light's attenuation: none beyond its range, else one over a polynomial of the distance.
ATTENUATION = re.compile(r'^(?P<indent>[ \t]*)float atten = (?P<beyond>dist > [\w\[\]\.]+) \? 0 : '
                         r'(?P<falloff>1\.0 / max\([^;]*\));', re.M)
# A light's specular term, added where the surface faces it.
SPECULAR = re.compile(r'^(?P<indent>[ \t]*)if \(nl > 0\) specular \+= (?P<term>[^;]*);', re.M)
# A transformed vertex's half-pixel shift, which a vertex on the target's left or top edge does not take.
EDGE_SHIFT = re.compile(
    r'^(?P<indent>[ \t]*)float2 ndc = float2\((?P<x>[^,;]*?) \+ \(v0\.x <= 0 \? 0 : depthRange\.z\), '
    r'(?P<y>[^,;]*?) - \(v0\.y <= 0 \? 0 : depthRange\.w\)\);', re.M)


def select_signed_clamp(match):
    return ('float inverse = 1.0 / %(x)s;\n'
            '\tfloat %(name)s = %(x)s == 0 ? %(zero)s : inverse;\n'
            '\tfloat above = %(above)s;\n'
            '\tfloat below = %(below)s;\n'
            '\treturn %(name)s > 0 ? above : below;' % match.groupdict())


def rule_parallel_vertex(source):
    source = SIGNED_CLAMP.sub(select_signed_clamp, source)
    source = ATTENUATION.sub(
        r'\g<indent>float falloff = \g<falloff>;\n\g<indent>float atten = \g<beyond> ? 0 : falloff;', source)
    source = SPECULAR.sub(
        r'\g<indent>float3 litSpecular = specular + (\g<term>);\n'
        r'\g<indent>specular = nl > 0 ? litSpecular : specular;', source)
    # An if around one assignment compiles to predication, where the ternary inside the constructor compiles to a branch
    # (cc3f9ebc1d5ffdb5, the title's 2D program: 37 cycles per instance as written, 30 parallel).
    return EDGE_SHIFT.sub(
        r'\g<indent>float shiftX = depthRange.z, shiftY = depthRange.w;\n'
        r'\g<indent>if (v0.x <= 0) shiftX = 0;\n'
        r'\g<indent>if (v0.y <= 0) shiftY = 0;\n'
        r'\g<indent>float2 ndc = float2(\g<x> + shiftX, \g<y> - shiftY);', source)


# ---------------------------------------------------------------------------------------------------------------
# The variant without the texture scale

# A 2D read of a pixel input, its coordinate scaled for the host's textures of another size (Jet2 host/shaders.cpp
# TextureFetch). The multiply makes the read dependent: the PDS prefetches a read only when the coordinate comes from
# the interpolator as it is (Graphics Internals Guide, line 307). The scale is (1, 1) for every texture but a linear one
# (Jet2 host/textures.cpp:596-597: sampled render targets and video).
PLAIN_READ = re.compile(r'\bFetch(\d)\(\(i\.t(\d)\)\.xy \* textureScale\[\1\]\.xy\)')


def has_plain_read(source):
    return PLAIN_READ.search(source) is not None


def rule_plain_reads(source):
    """For draws whose every sampled 2D stage has the scale (1, 1) (jet2/port/gxm/programs.h scale_is_one): the read
    takes the interpolator's .xy as it is. A projected read keeps its division and its scale."""
    return PLAIN_READ.sub(r'Fetch\1((i.t\2).xy)', source)


# ---------------------------------------------------------------------------------------------------------------
# The outputs word: which vertex outputs a pair of programs needs, and how wide. The bank stores one in every entry and
# the device compares them (jet2/port/gxm/bank.h). Bits 0-1, 2-3, 4-5 and 6-7 are TEXCOORD0 to 3: 0 not there, 1 two
# components, 2 three, 3 four, because a TEXCOORD takes 2, 3 or 4 coefficients of the parameter buffer (guide
# 1063-1075). Bit 8 is the fog coordinate (TEXCOORD4 in the generator's struct V2P), bit 9 COLOR0, bit 10 COLOR1.

ALL_OUTPUTS = 0x07FF
FOG_OUTPUT, COLOR0_OUTPUT, COLOR1_OUTPUT = 0x100, 0x200, 0x400
TEXCOORDS = 4
TEXCOORD_SEMANTICS = {'TEXCOORD%d' % n: n for n in range(TEXCOORDS)}
OUTPUT_BITS = {'TEXCOORD4': FOG_OUTPUT, 'COLOR0': COLOR0_OUTPUT, 'COLOR1': COLOR1_OUTPUT}


def texcoord_width(outputs, n):
    """The components of TEXCOORDn in an outputs word: 0 (not there), 2, 3 or 4."""
    field = outputs >> (2 * n) & 3
    return field + 1 if field else 0


def with_texcoord_width(outputs, n, width):
    """The outputs word with TEXCOORDn at `width` components: 0, 2, 3 or 4."""
    field = {0: 0, 2: 1, 3: 2, 4: 3}[width]
    return outputs & ~(3 << 2 * n) | field << 2 * n


def close_outputs(outputs):
    """What the vertex program of a pixel program that reads `outputs` must write: every texture coordinate below the
    highest one read at two components at least, and all four when the fog coordinate is read, which is TEXCOORD4. A
    fragment program is created without a vertex program (programs_vita.cpp), so the TEXCOORDs a vertex program writes
    must be one range from TEXCOORD0 (guide 848)."""
    highest = max([n for n in range(TEXCOORDS) if texcoord_width(outputs, n)], default=-1)
    if outputs & FOG_OUTPUT:
        highest = TEXCOORDS - 1
    for n in range(highest + 1):
        if not texcoord_width(outputs, n):
            outputs = with_texcoord_width(outputs, n, 2)
    return outputs


# A member of struct V2P as the generator writes it: `float4 t0 : TEXCOORD0`.
V2P_MEMBER = re.compile(r'(?P<type>\w+)\s+(?P<name>\w+)\s*:\s*(?P<semantic>\w+)')
MEMBER_ACCESS = re.compile(r'\s*\.\s*(\w+)')
SWIZZLE = re.compile(r'\s*\.\s*([xyzwrgba]{1,4})(?!\w)')
SWIZZLE_WIDTHS = dict(zip('xyzwrgba', (1, 2, 3, 4) * 2))   # the components a vector needs to have the letter
CLOSING_PARENTHESIS = re.compile(r'\s*\)')


def components(type_name):
    """The components of a declared type: float4 has 4, float 1."""
    return int(type_name[-1]) if type_name[-1].isdigit() else 1


def v2p_struct(cg):
    """(match of struct V2P, its members as (type, name, semantic)), or None when there is no such struct or it holds a
    declaration of another shape."""
    for match in STRUCT.finditer(cg):
        if match.group(1) != 'V2P':
            continue
        declarations = [d.strip() for d in strip_comments(match.group(2)).split(';') if d.strip()]
        members = [V2P_MEMBER.fullmatch(d) for d in declarations]
        if all(members):
            return match, [member.groups() for member in members]
    return None


def opens_a_group(text, at):
    """Whether the text before `at` ends in a parenthesis that only groups, as in `(i.t0).xy`; after a name, ")" or "]"
    it is a call's."""
    before = text[:at].rstrip()
    if not before.endswith('('):
        return False
    token = re.search(r'(\w+|\S)\s*$', before[:-1])
    return token is None or token.group(1) == 'return' or not re.fullmatch(r'\w+|[\])]', token.group(1))


def use_width(text, start, end, declared):
    """The components that one use of a member reads; text[start:end] is `i.member`. A swizzle says it, written after
    the member or after parentheses that hold only the member (`(i.t0).xy`); every other use reads the whole of it."""
    swizzle = SWIZZLE.match(text, end)
    if not swizzle and opens_a_group(text, start):
        closing = CLOSING_PARENTHESIS.match(text, end)
        swizzle = closing and SWIZZLE.match(text, closing.end())
    if not swizzle:
        return declared
    return max(SWIZZLE_WIDTHS[letter] for letter in swizzle.group(1))


def blank(text, span):
    """text with the characters of span as spaces, so that every other character keeps its place."""
    return text[:span[0]] + ' ' * (span[1] - span[0]) + text[span[1]:]


def input_reads(cg):
    """(the members of struct V2P, {name: components read}) of a pixel program, or None when it does not take its inputs
    through `main(V2P i)`. The struct passed whole, or a member it does not have, reads every member whole."""
    text = strip_comments(cg)
    struct = v2p_struct(text)
    main = re.search(r'\bmain\s*\(([^()]*)\)', text)
    parameter = main and re.fullmatch(r'\s*V2P\s+(\w+)\s*', main.group(1))
    if not struct or not parameter:
        return None
    match, members = struct
    declared = {name: components(type_name) for type_name, name, _ in members}
    # the uses are everywhere but in the struct itself and in main's parameter
    body = blank(blank(text, match.span()), main.span(1))
    reads = {}
    for use in re.finditer(r'(?<![\w.])%s(?!\w)' % parameter.group(1), body):
        member = MEMBER_ACCESS.match(body, use.end())
        if not member or member.group(1) not in declared:
            return members, declared
        name = member.group(1)
        width = use_width(body, use.start(), member.end(), declared[name])
        reads[name] = max(reads.get(name, 0), width)
    return members, reads


def outputs_word(members, reads):
    """The outputs word of the members read. A texture coordinate takes two components at least (guide 1075)."""
    word = 0
    for _, name, semantic in members:
        width = reads.get(name, 0)
        if not width:
            continue
        if semantic in TEXCOORD_SEMANTICS:
            word = with_texcoord_width(word, TEXCOORD_SEMANTICS[semantic], max(width, 2))
        else:
            word |= OUTPUT_BITS.get(semantic, 0)
    return word


def pixel_inputs(cg):
    """The outputs word a translated pixel program reads: too wide where a use cannot be classed, never too narrow."""
    found = input_reads(cg)
    return ALL_OUTPUTS if found is None else outputs_word(*found)


def redeclared(cg, match, members, widths):
    """cg with the members of struct V2P (`match` and `members` from v2p_struct) declared at widths, {name: components}:
    0 removes the member, fewer than it has narrow it. A member widths does not name stays as it is."""
    body = match.group(2)
    for type_name, name, semantic in members:
        width = widths.get(name)
        if width is None:
            continue
        declaration = r'\b%s\s+%s\s*:\s*%s\s*;' % (type_name, name, semantic)
        if not width:
            body = re.sub(r'[ \t]*%s[ \t]*(?:\r?\n)?' % declaration, '', body, count=1)
        elif width < components(type_name):
            narrowed = type_name[:-1] + str(width)
            body = re.sub(r'\b%s(?=\s+%s\s*:)' % (type_name, name), narrowed, body, count=1)
    return cg[:match.start(2)] + body + cg[match.end(2):]


def rule_pixel_inputs(cg):
    """(cg with struct V2P declaring only the inputs the program reads, each texture coordinate at the width it reads;
    the word). The position stays, and so does a program whose inputs cannot be read. The compiled code is the same:
    only declarations nothing reads are gone (test_build_bank.RealCompilerTest)."""
    found = input_reads(cg)
    if found is None:
        return cg, ALL_OUTPUTS
    members, reads = found
    widths = {}
    for type_name, name, semantic in members:
        read = reads.get(name, 0)
        if read > components(type_name):
            raise TranslateError('pixel input %s is read to %d components and declared %s' % (name, read, type_name))
        if semantic in TEXCOORD_SEMANTICS:
            widths[name] = max(read, 2) if read else 0   # two components at least (guide 1075)
        elif semantic in OUTPUT_BITS:
            widths[name] = components(type_name) if read else 0
    return redeclared(cg, v2p_struct(cg)[0], members, widths), outputs_word(members, reads)


# ---------------------------------------------------------------------------------------------------------------
# The vertex program written for an outputs word


def blank_comments(text):
    """text with every comment as spaces, so that every other character keeps its place."""
    return re.sub(r'/\*.*?\*/|//[^\n]*', lambda found: re.sub(r'[^\n]', ' ', found.group(0)), text, flags=re.S)


def plain_write(code, use, name):
    """(start, end, expression span) of the statement `o.name = expression;` that begins at `use`, a match of `o.name`
    in code without comments. Any other use of an output that changes is refused: a read, a swizzled or compound write,
    or a write that is not a statement of its own (`if (x) o.t0 = y;`)."""
    before = code[:use.start()].rstrip()
    assign = re.compile(r'\s*=(?!=)\s*').match(code, use.end())
    if (before and before[-1] not in ';{}') or not assign:
        raise TranslateError('%s is used other than as a plain write: %r' % (name, code[use.start():use.end() + 20]))
    depth = 0
    for index in range(assign.end(), len(code)):
        if code[index] in '([{':
            depth += 1
        elif code[index] in ')]}':
            depth -= 1
        elif code[index] == ';' and depth == 0:
            return use.start(), index + 1, (assign.end(), index)
    raise TranslateError('no ; ends the write of %s' % name)


def cut(text, start, end):
    """text without text[start:end], and without its line when nothing else is left on that."""
    line_start = text.rfind('\n', 0, start) + 1
    line_end = text.find('\n', end)
    line_end = len(text) if line_end < 0 else line_end + 1
    if not text[line_start:start].strip() and not text[end:line_end].strip():
        return text[:line_start] + text[line_end:]
    return text[:start] + text[end:]


def vertex_widths(members, outputs):
    """{name: components} of the members of struct V2P that the outputs word speaks of: what the program writes."""
    widths = {}
    for type_name, name, semantic in members:
        if semantic in TEXCOORD_SEMANTICS:
            widths[name] = texcoord_width(outputs, TEXCOORD_SEMANTICS[semantic])
            if widths[name] > components(type_name):
                raise TranslateError('%d components of %s asked of a %s' % (widths[name], name, type_name))
        elif semantic in OUTPUT_BITS:
            widths[name] = components(type_name) if outputs & OUTPUT_BITS[semantic] else 0
    return widths


def rule_vertex_outputs(cg, outputs):
    """A translated vertex program that writes exactly close_outputs(outputs): the other members of struct V2P gone and
    the narrowed texture coordinates declared and written at their width. `o.pos` stays, and so does everything else:
    the compiler removes what only fed an output that is gone."""
    outputs = close_outputs(outputs)
    if outputs == ALL_OUTPUTS:
        return cg
    struct = v2p_struct(cg)
    code = blank_comments(cg)
    variables = re.findall(r'\bV2P\s+(\w+)\s*[;=]', code)
    if not struct or not variables:
        raise TranslateError('the outputs cannot be trimmed: no struct V2P, or no variable of it')
    match, members = struct
    widths = vertex_widths(members, outputs)
    edits = []
    for type_name, name, semantic in members:
        width = widths.get(name)
        if width is None or width >= components(type_name):
            continue          # written as the program writes it
        for use in re.finditer(r'(?<![\w.])(?:%s)\s*\.\s*%s(?!\w)' % ('|'.join(variables), name), code):
            start, end, (value, value_end) = plain_write(code, use, name)
            written = '%s = (%s).%s;' % (use.group(0), cg[value:value_end].rstrip(), 'xyzw'[:width])
            edits.append((start, end, written if width else ''))
    declared = redeclared(cg, match, members, widths)
    shift = len(declared) - len(cg)   # every statement is after the struct
    for start, end, written in sorted(edits, reverse=True):
        start, end = start + shift, end + shift
        declared = declared[:start] + written + declared[end:] if written else cut(declared, start, end)
    return declared


# ---------------------------------------------------------------------------------------------------------------
# Half precision (a pixel program's own arithmetic)

# The SGX's operands hold 64 bits: a half4 fits one, a float4 needs the three 128-bit internal registers (the SDK's
# graphics guide, "USSE registers": `i` is "needed for float4 ops ... half4 fits in 64 bits and does not need GPI").
# A program's result is a half4 already (the default format of COLOR0). So a pixel program computes its colours as
# halves. What stays a float: the texture coordinates and everything they are made of (a half has 11 bits: a
# coordinate of a tiled 512-texel texture would move by texels), the fog distance, and the declarations of the
# constants, whose rows the processor writes (block_layout). psp2shaderperf: 9 to 6 and 12 to 9 cycles for the title's
# commonest programs, never more than before (measured 2026-12-23 on 20 programs).
FLOAT_TYPE = re.compile(r'\bfloat([234]?)\b')
COLOUR_INPUT = re.compile(r':\s*COLOR\d')
MAIN = re.compile(r'\bfloat4(\s+main\s*\()')
HEAD_FUNCTION = re.compile(r'^float4\s+(\w+)\s*\(', re.M)
TEXTURE_READ = re.compile(r'\b(?:Fetch\w*|tex2D|tex2Dlod|tex2Dproj|texCUBE|tex3D)\s*\(')
BUMP_OFFSET = re.compile(r'^[ \t]*float2 offset\d[^;]*;', re.M)
# The constants main reads as colours. In one expression with halves a float operand makes the whole expression a
# float one (or, for lerp, one the compiler refuses as ambiguous), so each use is made a half.
COLOUR_CONSTANT = re.compile(r'\b(constant[01]\[\d+\]|finalConstant[01]|textureFactor|fogColor|bumpLuminance\[\d+\])')
# How main begins in every program of the generator (Jet2's combiner and fixed-function programs): its registers.
# Only there is it known that coordinates are made in the reads' arguments and nowhere else. Jet2's own two programs
# (a four-tap and an n-by-n filter) keep a coordinate and a sum of many reads in locals: those stay floats.
GENERATOR_REGISTERS = re.compile(r'\bfloat4 zero = 0, v0 = i\.d0, v1 = i\.d1;')
# A register (a texture's result, r0/r1, a vertex colour) named in a read's argument: the colour is the coordinate.
COLOUR_REGISTER = re.compile(r'(?<![\w.])[trv]\d\b')


def reads_at_a_colour(body):
    """Whether a texture read of main takes a register's value as its coordinate (the Xbox's dependent AR and GB reads,
    which look a table up). As a half the value could land on the next texel."""
    for found in TEXTURE_READ.finditer(body):
        if COLOUR_REGISTER.search(body[found.end():matching(body, found.end() - 1, '(', ')')]):
            return True
    return False


def float_spans(body):
    """The parts of main that stay as they are: the argument of every texture read and the offset of a bumped read
    (coordinates), and the expression of the fog factor (a distance). Sorted (start, end) pairs."""
    spans = [(found.end(), matching(body, found.end() - 1, '(', ')')) for found in TEXTURE_READ.finditer(body)]
    spans += [found.span() for found in BUMP_OFFSET.finditer(body)]
    for found in re.finditer(r'^[ \t]*float fogFactor\s*=[^;]*;', body, re.M):
        spans.append((found.start() + found.group(0).index('='), found.end()))
    return sorted(spans)


def halved_outside(body, spans):
    """body with its float types as half types and its colour constants as halves, outside the spans."""
    def halved(text):
        return COLOUR_CONSTANT.sub(r'half4(\1)', FLOAT_TYPE.sub(r'half\1', text))
    pieces, at = [], 0
    for start, end in spans:
        if start < at:
            continue          # inside a span already kept (a read in a read's argument)
        pieces += [halved(body[at:start]), body[start:end]]
        at = end
    return ''.join(pieces) + halved(body[at:])


def halved_head(head):
    """What stands before main: the colour inputs and the reads' results become halves. A read's own arithmetic is
    its coordinates', and stays."""
    for name in HEAD_FUNCTION.findall(head):
        if not name.startswith('Fetch'):
            raise TranslateError('a function the half precision rule does not know: %s' % name)
    lines = []
    for line in head.split('\n'):
        if COLOUR_INPUT.search(line):
            line = FLOAT_TYPE.sub(r'half\1', line)
        line = re.sub(r'^float4(\s+Fetch\w*\s*\()', r'half4\1', line)
        line = re.sub(r'^(\s*)float4(\s+sum\b)', r'\1half4\2', line)          # the sum of a blurred read's taps
        line = line.replace('return float4(FetchRaw', 'return half4(FetchRaw')   # a read that sets the alpha
        lines.append(line)
    return '\n'.join(lines)


def rule_half_precision(cg):
    """A translated pixel program of the generator's shape whose colour arithmetic is in halves. A program of another
    shape, and one that reads a texture at a colour's value, is left as it is."""
    main = MAIN.search(cg)
    if not main or not v2p_struct(cg) or not GENERATOR_REGISTERS.search(cg, main.end()):
        return cg
    body = cg[main.end():]
    if reads_at_a_colour(body):
        return cg
    return halved_head(cg[:main.start()]) + 'half4' + main.group(1) + halved_outside(body, float_spans(body))


# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules

LEFT_OVER = re.compile(r'\b(SV_\w+|cbuffer|SamplerState|Texture(?:1D|2D|3D|Cube)\w*|Buffer\s*<|StructuredBuffer|'
                       r'\[unroll\]|\[branch\]|\[flatten\]|\.Sample\w*\s*\(|asfloat|asuint|mad\s*\()')


def translate(source, blur=True, alpha_test=True, reference=False, scale=True, outputs=ALL_OUTPUTS, half=False):
    """The whole translation of one source. blur=False makes the variant without the blur taps, alpha_test=False the
    one without the alpha test. reference=True leaves out the cost rules of M29b: the programs as they were before them,
    the second set of the device's frame compare (build_bank.py --reference). scale=False makes the variant whose plain
    2D reads take no texture scale. outputs other than ALL_OUTPUTS makes the vertex program that writes only that word,
    closed (rule_vertex_outputs); a pixel program declares what it reads. half=True makes a pixel program compute its
    colours in half precision (rule_half_precision); a vertex program is the same either way."""
    stage = stage_of(source)
    if stage == 'pixel' and outputs != ALL_OUTPUTS:
        raise TranslateError('a pixel program has no outputs word to write')
    mask = attribute_mask(source)
    layout = block_layout(source)
    cg = source if alpha_test else rule_drop_alpha_test(source)
    if not reference:
        cg = rule_drop_repeated_saturate(cg)
        cg = rule_parallel_vertex(cg)
        cg = rule_screen_tail(cg)
    cg = rule_tag_depth(cg)   # after the tail's rule, which knows the line as Jet2 writes it
    cg = rule_relative_reads(cg, branchless=not reference)
    cg = rule_bounded_constant_read(cg)
    cg = rule_zero_product(cg)
    if not blur:
        cg = rule_drop_blur(cg)
    if not scale:
        cg = rule_plain_reads(cg)
    if not reference:
        cg = ranges.drop_proven_saturates(cg)   # after the variant rules: a blurred read is not known
    cg = rule_constant_blocks(cg)
    cg, samplers = rule_texture_declarations(cg)
    cg = rule_sampler_states(cg)
    cg = rule_sample_calls(cg, samplers)
    if stage == 'pixel':
        cg, outputs = rule_pixel_inputs(cg)   # after the variant rules: a variant may read less
    else:
        cg, outputs = rule_vertex_outputs(cg, outputs), close_outputs(outputs)
    cg = rule_position_semantic(cg, stage)
    cg = rule_target_semantic(cg)
    cg = rule_vertex_index(cg)
    cg = rule_unsigned_types(cg)
    cg = rule_unroll(cg)
    if half and stage == 'pixel':
        cg = rule_half_precision(cg)
    if not reference:
        # both after the halving: the fog's scale stays in floats, and it decides what the alpha test's bound is. A
        # program with the blur taps computes nothing of them in its secondary program.
        blurred = blur and has_blur(source)
        if not blurred:
            cg = rule_linear_fog(cg)
        cg = rule_alpha_compare(cg, halves=not blurred)
    left = LEFT_OVER.search(strip_comments(cg))
    if left:
        raise TranslateError('HLSL left over after the rules: %r' % left.group(0))
    return Translation(cg, stage, mask, samplers, layout, outputs)


def main():
    parser = argparse.ArgumentParser(description='translate one HLSL source to Cg')
    parser.add_argument('source')
    parser.add_argument('--out')
    parser.add_argument('--no-blur', action='store_true')
    options = parser.parse_args()
    with open(options.source, 'r', encoding='utf-8', newline='') as stream:
        result = translate(stream.read(), blur=not options.no_blur)
    if options.out:
        with open(options.out, 'w', encoding='utf-8', newline='\n') as stream:
            stream.write(result.cg)
    else:
        sys.stdout.write(result.cg)


if __name__ == '__main__':
    main()
