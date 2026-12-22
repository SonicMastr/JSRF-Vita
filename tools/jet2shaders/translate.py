#!/usr/bin/env python3
"""The one HLSL dialect Jet2 writes, turned into the Cg psp2cgc accepts (profiles sce_vp_psp2 and sce_fp_psp2).

This is not a general HLSL translator. It knows the constructs the generator of the user's clone uses, one rule per
construct, and refuses a source that still holds HLSL afterwards, so a new construct is noticed when it is first
compiled rather than as an odd compiler message.

References are to the Vita SDK reference, Graphics_Internals_Guide.md ("guide" below).

Rule list, in the order translate() applies them:

  rule_relative_reads          a0 clamped where it is written, c[a0 + k] read directly (cost)
  rule_bounded_constant_read   a checked c[index] read loads at a clamped index
  rule_zero_product            the 0 x anything = 0 product as one vector test (cost)
  rule_drop_blur               (variant) FetchN without the blur taps
  rule_constant_blocks         cbuffer -> uniforms of user uniform buffer 0 (guide 5.6)
  rule_texture_declarations    Texture2D/TextureCube/Texture3D -> sampler on TEXUNIT (guide 5.6)
  rule_sampler_states          SamplerState declarations removed
  rule_sample_calls            .Sample/.SampleLevel -> tex2D/texCUBE/tex2Dlod (guide 5.1)
  rule_position_semantic       SV_Position -> POSITION (vertex output) or WPOS (fragment input) (guide 5.5)
  rule_target_semantic         SV_Target -> COLOR0 (guide 5.5)
  rule_vertex_index            uint id : SV_VertexID -> unsigned int id : INDEX (guide 5.5)
  rule_unsigned_types          uint -> unsigned int
  rule_unroll                  [unroll] -> #pragma loop (unroll: always) (guide 5.8)

What needs no rule, because psp2cgc takes it as HLSL writes it (checked with hand-written probes): struct inputs and
outputs with ATTRn, COLORn and TEXCOORDn semantics, mul() with float4x4 and a (float3x3) cast, (float4)(a < b),
scalar swizzles, a scalar assigned to a vector, clip(), discard, and saturate/lerp/frac/exp2/log2/rsqrt/round/reflect.
"""
import argparse
import re
import sys

BLOCK_BYTES = '__bytes__'      # the key of block_layout() that holds the size of the whole block
ROW_BYTES = 16                 # every member of the blocks is made of 16-byte rows (float4, float4x4)


class TranslateError(Exception):
    """A construct this translator has no rule for; the text says which."""


class Translation:
    def __init__(self, cg, stage, attribute_mask, samplers, layout):
        self.cg = cg
        self.stage = stage                        # 'vertex' or 'pixel'
        self.attribute_mask = attribute_mask      # bit n: an ATTRn input
        self.samplers = samplers                  # name -> (unit, '2D' | 'CUBE' | '3D')
        self.layout = layout                      # member -> byte offset in uniform buffer 0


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
# A relative constant read

BOUNDED_READ = re.compile(
    r'return\s*\(index\s*<\s*0\s*\|\|\s*index\s*>\s*(\d+)\)\s*\?\s*float4\(0,0,0,0\)\s*:\s*(\w+)\[index\]\s*;')


def rule_bounded_constant_read(source):
    """A vector select evaluates both sides in Cg, so `(out of range) ? 0 : c[index]` loads c[index] even when the
    index is out of range, and past the end of the block that load can reach unmapped memory. Load at the clamped
    index and select afterwards. (psp2cgc has no int clamp: D5476, ambiguous overloads.)"""
    def replace(match):
        last, array = match.group(1), match.group(2)
        clamped = 'index < 0 ? 0 : (index > %s ? %s : index)' % (last, last)
        return ('float4 loaded = %s[%s]; return (index < 0 || index > %s) ? float4(0,0,0,0) : loaded;'
                % (array, clamped, last))

    return BOUNDED_READ.sub(replace, source)


# ---------------------------------------------------------------------------------------------------------------
# What the NV2A rules cost. The vertex programs keep two of them in helper functions, and on the SGX those helpers
# were most of the program: the worst one measured 1306 cycles a vertex with them as written and 236 with the two
# rules below (psp2shaderperf).

RELATIVE_CALL = re.compile(r'\bConstant\s*\((?!int\b)')
RELATIVE_OFFSET = re.compile(r'\bConstant\s*\(\s*(\d+)\s*\+\s*a0\s*\)')
ADDRESS_WRITE = re.compile(r'(?<![\w.])a0\s*=(?!=)\s*')
FLOORED = re.compile(r'\(int\)\s*floor\s*\(')
LAST_CONSTANT = re.compile(r'index\s*>\s*(\d+)\)\s*\?\s*float4\(0,0,0,0\)')


def rule_relative_reads(source):
    """Every c[a0 + k] read checks its own index: a comparison pair and a vector select per read. Instead, clamp a0
    once where it is written, to the range that keeps every k + a0 inside the constants, and read c[] directly. A read
    that was in range reads the same register; one that was out of range reads the nearest register instead of zero.
    A source with a read or a write of a0 of any other shape keeps its checks."""
    last = LAST_CONSTANT.search(source)
    offsets = [int(k) for k in RELATIVE_OFFSET.findall(source)]
    if not last or not offsets or len(offsets) != len(RELATIVE_CALL.findall(source)):
        return source
    low, high = -min(offsets), int(last.group(1)) - max(offsets)
    writes = [m for m in ADDRESS_WRITE.finditer(source) if not source.startswith('0;', m.end())]
    if low > high or not all(FLOORED.match(source, m.end()) for m in writes):
        return source
    for write in reversed(writes):
        floored = FLOORED.match(source, write.end())
        closing = matching(source, floored.end() - 1, '(', ')')
        value = source[floored.end():closing]
        # Comparisons, not clamp(): they are false for a NaN, which so takes the low end.
        statement = ('{ float address = floor(%s); a0 = (int)(address >= %.1f ? (address <= %.1f ? address : %.1f) '
                     ': %.1f); }' % (value, low, high, high, low))
        end = source.index(';', closing) + 1
        source = source[:write.start()] + statement + source[end:]
    return RELATIVE_OFFSET.sub(r'c[\1 + a0]', source)


PRODUCT = re.compile(r'float4\s+Mul\s*\(\s*float4\s+(\w+)\s*,\s*float4\s+(\w+)\s*\)\s*\{')


def rule_zero_product(source):
    """The NV2A has 0 x anything = 0, infinity included. The helper says it with a select a component; the smaller of
    the two magnitudes is 0 exactly when either operand is, so one vector test says the same."""
    found = PRODUCT.search(source)
    if not found:
        return source
    a, b = found.groups()
    closing = matching(source, found.end() - 1, '{', '}')
    body = (' float4 smallest = min(abs(%s), abs(%s)); return (smallest == 0) ? float4(0,0,0,0) : %s * %s; '
            % (a, b, a, b))
    return source[:found.end()] + body + source[closing:]


# ---------------------------------------------------------------------------------------------------------------
# The variant without blur

FETCH = re.compile(r'float4\s+Fetch(?:Raw)?(\d)\s*\(\s*float2\s+uv\s*\)\s*\{')


def has_blur(source):
    return re.search(r'\bif\s*\(\s*step\.x\s*==\s*0\s*\)\s*return\s+sum\s*;', source) is not None


def rule_drop_blur(source):
    """The 16-tap blur of FetchN is taken only when the block's textureScale[N].zw is not 0, which the host knows at
    draw time. Its conditional reads and temporaries cost even when not taken, so the bank also holds a variant of each
    such program that is a single fetch, and the backend picks it when no stage blurs."""
    position = 0
    while True:
        match = FETCH.search(source, position)
        if not match:
            return source
        opening = match.end() - 1
        closing = matching(source, opening, '{', '}')
        body = source[opening + 1:closing]
        if has_blur(body):
            stage = match.group(1)
            body = ' return texture%s.Sample(sampler%s, uv); ' % (stage, stage)
            source = source[:opening + 1] + body + source[closing:]
        position = opening + 1


# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules

LEFT_OVER = re.compile(r'\b(SV_\w+|cbuffer|SamplerState|Texture(?:1D|2D|3D|Cube)\w*|Buffer\s*<|StructuredBuffer|'
                       r'\[unroll\]|\[branch\]|\[flatten\]|\.Sample\w*\s*\(|asfloat|asuint|mad\s*\()')


def translate(source, blur=True):
    """The whole translation of one source. blur=False makes the variant without the blur taps."""
    stage = stage_of(source)
    mask = attribute_mask(source)
    layout = block_layout(source)
    cg = rule_relative_reads(source)
    cg = rule_bounded_constant_read(cg)
    cg = rule_zero_product(cg)
    if not blur:
        cg = rule_drop_blur(cg)
    cg = rule_constant_blocks(cg)
    cg, samplers = rule_texture_declarations(cg)
    cg = rule_sampler_states(cg)
    cg = rule_sample_calls(cg, samplers)
    cg = rule_position_semantic(cg, stage)
    cg = rule_target_semantic(cg)
    cg = rule_vertex_index(cg)
    cg = rule_unsigned_types(cg)
    cg = rule_unroll(cg)
    left = LEFT_OVER.search(strip_comments(cg))
    if left:
        raise TranslateError('HLSL left over after the rules: %r' % left.group(0))
    return Translation(cg, stage, mask, samplers, layout)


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
