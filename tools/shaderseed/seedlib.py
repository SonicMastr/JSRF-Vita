"""The Vita shader cache's formats, for preparing its records on the PC (tools/shaderseed/shaderseed.py).

Every format here mirrors code that reads or writes it on the device; each function names its source:
  - the record (libs/rhi/src/gles2/program_cache.cpp, encode_program_cache/decode_program_cache): "JSRFPB01", the
    driver, identity and binary lengths, a zero flags word, the binary's FNV-1a 64 checksum, then the three byte strings;
  - the record's file name (program_cache_key): FNV-1a 64 of driver, one NUL byte, identity, as 16 lowercase hex digits;
  - the driver string (vita_program_cache_driver, vita_compiler_identity, libs/rhi/src/gles2/vita_compiler.h);
  - the identity (libs/rhi/src/gles2/shader_plan.cpp, shader_plan_identity) and the deferred warm-up plan record
    (encode_shader_plan), whose identity is "JSRF deferred shader plan v1";
  - the binary (vitaGL ed51b21 source/custom_shaders.c, glGetProgramBinary and serialize_shader): the highest bound
    attribute index, 16 SceGxmVertexAttribute records (8 bytes: stream index, offset, format, component count,
    register index), then the vertex and the fragment stage, each a byte length, a matrix-uniform count, the matrix
    uniforms' GXP parameter indices and the GXP program itself;
  - the GXP program header and parameter table (Vita3K gxm/types.h SceGxmProgram and SceGxmProgramParameter; the same
    fields program_cache.cpp's valid_vita_program_metadata bounds).

No game data lives in this file: identities, programs and records are the user's, and stay outside the repository.
"""
import re
import struct

RECORD_MAGIC = b"JSRFPB01"
RECORD_HEADER_BYTES = 32
MAX_BINARY_BYTES = 4 << 20       # kMaxProgramBinaryBytes
MAX_IDENTITY_BYTES = 256 << 10   # kMaxProgramIdentityBytes
PLAN_IDENTITY = b"JSRF deferred shader plan v1"
IDENTITY_HEADER = b"JSRF GLES2 program v2 pair semantics\nbindings\n"
STRICT_LINE = b"strict NV2A vertex fastmath=0 fastprecision=0\n"
IDENTITY_LOG_LABEL = b"JSRF shader identity v1"   # libs/rhi/src/gles2/shader_identity_log.cpp
ATTRIBUTE_SLOTS = 16              # vitaGL VERTEX_ATTRIBS_NUM
UNBOUND_REGISTER = 0xDEAD         # vitaGL glCreateProgram's register index for a slot nothing is bound to
PREFIX_BYTES = 4 + 8 * ATTRIBUTE_SLOTS
GXP_HEADER_BYTES = 156
PARAMETER_BYTES = 16
CATEGORY_ATTRIBUTE = 0            # SceGxmParameterCategory
CATEGORY_UNIFORM = 1


def fnv1a64(*parts):
    """FNV-1a 64 (RFC 9923) over the concatenated byte strings, as program_cache.cpp's hash_bytes."""
    value = 14695981039346656037
    for part in parts:
        for byte in part:
            value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return value


def cache_key(driver, identity):
    """program_cache_key: the record's file name without ".bin"."""
    return "%016x" % fnv1a64(driver, b"\0", identity)


def identity_file_name(identity):
    """shader_identity_file_name: how --shader-identities names an identity's file."""
    return cache_key(IDENTITY_LOG_LABEL, identity) + ".identity"


def compiler_identity(optimization=1, fast_math=True, fast_precision=False, fast_int=True):
    """vita_compiler_identity with vita_compiler.h's settings by default (SHARK_OPT_SAFE is 1 in vitashark.h)."""
    return "shark O%d fastmath=%d fastprecision=%d fastint=%d" % (optimization, fast_math, fast_precision, fast_int)


def driver_string(archive_sha256, compiler=None, tag=""):
    """vita_program_cache_driver: the namespace every record of one build carries."""
    if not re.fullmatch(r"[0-9a-f]{64}", archive_sha256):
        raise ValueError("the vitaGL archive SHA-256 must be 64 lowercase hex digits")
    driver = "vitaGL program format v1 %s %s" % (archive_sha256, compiler or compiler_identity())
    if tag:
        driver += " " + tag
    return driver.encode("ascii")


def encode_record(driver, identity, binary):
    """encode_program_cache."""
    if not (len(driver) <= 1024 and len(identity) <= MAX_IDENTITY_BYTES and 0 < len(binary) <= MAX_BINARY_BYTES):
        raise ValueError("record sizes out of bounds")
    header = RECORD_MAGIC + struct.pack("<IIIIQ", len(driver), len(identity), len(binary), 0, fnv1a64(binary))
    return header + driver + identity + binary


def decode_record(data):
    """The record's (driver, identity, binary), or ValueError: decode_program_cache's checks without the expected
    driver and identity, which the caller compares."""
    if len(data) < RECORD_HEADER_BYTES or data[:8] != RECORD_MAGIC:
        raise ValueError("not a JSRFPB01 record")
    driver_bytes, identity_bytes, binary_bytes, flags, checksum = struct.unpack_from("<IIIIQ", data, 8)
    if flags != 0 or driver_bytes > 1024 or identity_bytes > MAX_IDENTITY_BYTES or not 0 < binary_bytes <= MAX_BINARY_BYTES:
        raise ValueError("record header out of bounds")
    start = RECORD_HEADER_BYTES
    if len(data) != start + driver_bytes + identity_bytes + binary_bytes:
        raise ValueError("record length differs from its header")
    driver = data[start:start + driver_bytes]
    identity = data[start + driver_bytes:start + driver_bytes + identity_bytes]
    binary = data[start + driver_bytes + identity_bytes:]
    if fnv1a64(binary) != checksum:
        raise ValueError("record checksum differs")
    return driver, identity, binary


class Pair:
    """A ShaderPlan: the two GLSL sources, the ordered attribute bindings and the strict NV2A profile."""

    def __init__(self, vertex, fragment, attributes, strict):
        self.vertex, self.fragment, self.attributes, self.strict = vertex, fragment, list(attributes), strict

    def identity(self):
        """shader_plan_identity (without its size limits, which parse_identity and the device check)."""
        out = IDENTITY_HEADER + (STRICT_LINE if self.strict else b"")
        for index, name in enumerate(self.attributes):
            out += b"%d %s\n" % (index, name)
        out += b"vertex %d\n" % len(self.vertex) + self.vertex
        out += b"fragment %d\n" % len(self.fragment) + self.fragment
        return out


def parse_identity(identity):
    """The Pair an identity describes, or ValueError. The result's identity() must give the same bytes back."""
    if not identity.startswith(IDENTITY_HEADER):
        raise ValueError("not a GLES2 program identity")
    cursor = len(IDENTITY_HEADER)
    strict = identity.startswith(STRICT_LINE, cursor)
    if strict:
        cursor += len(STRICT_LINE)
    attributes = []
    while True:
        match = re.compile(rb"(\d+) ([A-Za-z_][A-Za-z0-9_]*)\n").match(identity, cursor)
        if not match:
            break
        if int(match.group(1)) != len(attributes):
            raise ValueError("attribute bindings out of order")
        attributes.append(match.group(2))
        cursor = match.end()
    stages = []
    for label in (b"vertex", b"fragment"):
        match = re.compile(rb"%s (\d+)\n" % label).match(identity, cursor)
        if not match:
            raise ValueError("missing %s source" % label.decode())
        length = int(match.group(1))
        start = match.end()
        if start + length > len(identity):
            raise ValueError("truncated %s source" % label.decode())
        stages.append(identity[start:start + length])
        cursor = start + length
    pair = Pair(stages[0], stages[1], attributes, strict)
    if cursor != len(identity) or pair.identity() != identity:
        raise ValueError("identity is not canonical")
    if len(attributes) > 9 or not pair.vertex or not pair.fragment or b"\0" in pair.vertex + pair.fragment:
        raise ValueError("identity outside shader_plan.cpp's limits")
    return pair


def decode_plan(binary):
    """decode_shader_plan's payload (the record's binary under PLAN_IDENTITY) as a Pair."""
    def word(offset):
        return struct.unpack_from("<I", binary, offset)[0]
    strict, count = word(0), word(4)
    if strict > 1 or count > 9:
        raise ValueError("plan header out of bounds")
    cursor, strings = 8, []
    for _ in range(count + 2):
        length = word(cursor)
        strings.append(binary[cursor + 4:cursor + 4 + length])
        cursor += 4 + length
    if cursor != len(binary):
        raise ValueError("plan length differs")
    return Pair(strings[-2], strings[-1], strings[:-2], strict == 1)


def split_binary(binary):
    """split_vita_program_binary: (highest index, register indices, [(matrix indices, GXP) for vertex, fragment])."""
    if len(binary) < PREFIX_BYTES or struct.unpack_from("<I", binary, 0)[0] > ATTRIBUTE_SLOTS:
        raise ValueError("binary prefix out of bounds")
    highest = struct.unpack_from("<I", binary, 0)[0]
    registers = []
    for slot in range(ATTRIBUTE_SLOTS):
        stream, offset, fmt, components, register = struct.unpack_from("<HHBBH", binary, 4 + 8 * slot)
        if (stream, offset, fmt, components) != (0, 0, 0, 0):
            raise ValueError("attribute slot %d has stream fields set" % slot)
        registers.append(register)
    cursor, stages = PREFIX_BYTES, []
    for _ in range(2):
        if len(binary) - cursor < 8:
            raise ValueError("truncated stage")
        size, matrices = struct.unpack_from("<II", binary, cursor)
        if size < 8 or size > len(binary) - cursor - 4 or matrices > (size - 4) // 4:
            raise ValueError("stage length out of bounds")
        indices = list(struct.unpack_from("<%dI" % matrices, binary, cursor + 8))
        gxp = binary[cursor + 8 + 4 * matrices:cursor + 4 + size]
        stages.append((indices, gxp))
        cursor += 4 + size
    if cursor != len(binary):
        raise ValueError("binary length differs from its stages")
    return highest, registers, stages


def serialize_stage(matrix_indices, gxp):
    """serialize_shader with save_bindings false, behind glGetProgramBinary's byte length."""
    body = struct.pack("<I", len(matrix_indices)) + b"".join(struct.pack("<I", i) for i in matrix_indices) + gxp
    return struct.pack("<I", len(body)) + body


def assemble_binary(highest, registers, vertex, fragment):
    """glGetProgramBinary's output. `vertex` and `fragment` are (matrix indices, GXP)."""
    prefix = struct.pack("<I", highest) + b"".join(struct.pack("<HHBBH", 0, 0, 0, 0, r) for r in registers)
    return prefix + serialize_stage(*vertex) + serialize_stage(*fragment)


class Parameter:
    def __init__(self, index, name, category, components, array_size, resource):
        self.index, self.name, self.category = index, name, category
        self.components, self.array_size, self.resource = components, array_size, resource


def gxp_parameters(gxp):
    """The GXP's parameter table, in table order (what sceGxmProgramGetParameter and FindParameterByName walk)."""
    if len(gxp) < GXP_HEADER_BYTES or gxp[:4] != b"GXP\0":
        raise ValueError("not a GXP program")
    size = struct.unpack_from("<I", gxp, 8)[0]
    if not GXP_HEADER_BYTES <= size <= len(gxp):
        raise ValueError("GXP size out of bounds")
    count, relative = struct.unpack_from("<II", gxp, 36)
    table = 40 + relative
    if count and (table < GXP_HEADER_BYTES or table + count * PARAMETER_BYTES > size):
        raise ValueError("GXP parameter table out of bounds")
    out = []
    for index in range(count):
        at = table + index * PARAMETER_BYTES
        name_offset, flags = struct.unpack_from("<iH", gxp, at)
        array_size, resource = struct.unpack_from("<Ii", gxp, at + 8)
        name_at = at + name_offset
        end = gxp.find(b"\0", name_at, size)
        if name_at < 0 or end < 0:
            raise ValueError("GXP parameter name out of bounds")
        out.append(Parameter(index, gxp[name_at:end], flags & 15, (flags >> 8) & 15, array_size, resource))
    return out


def attribute_registers(gxp, attributes):
    """The binary's prefix as vitaGL builds it for this vertex GXP and these ordered bindings: (highest, registers).

    vitaGL ed51b21 custom_shaders.c: glCreateProgram sets every slot's register index to 0xDEAD and the highest index
    to 0; glAttachShader of the vertex shader in VGL_MODE_SHADER_PAIR (gl_context's begin_shader_pair) runs
    set_default_attrib_binding, which gives the attribute parameters, in table order, the slots from 0 up; then
    programs.cpp's link() calls glBindAttribLocation for each binding in order, which skips a name the program does not
    have, moves a slot already holding the parameter's register to the bound slot's old register, and raises the highest
    index past the bound slot."""
    parameters = gxp_parameters(gxp)
    registers = [UNBOUND_REGISTER] * ATTRIBUTE_SLOTS
    highest = 0
    for parameter in parameters:
        if parameter.category == CATEGORY_ATTRIBUTE:
            registers[highest] = parameter.resource
            highest += 1
    by_name = {}
    for parameter in parameters:
        by_name.setdefault(parameter.name, parameter)   # FindParameterByName returns the first
    for slot, name in enumerate(attributes):
        parameter = by_name.get(name)
        if parameter is None or parameter.category != CATEGORY_ATTRIBUTE:
            continue
        for old in range(highest):
            if registers[old] == parameter.resource:
                registers[old] = registers[slot]
                break
        registers[slot] = parameter.resource
        highest = max(highest, slot + 1)
    return highest, registers


_MATRIX_UNIFORM = re.compile(rb"\buniform\s+(?:(?:lowp|mediump|highp)\s+)?mat[234]\s+([A-Za-z_][A-Za-z0-9_]*)\s*;")


def glsl_matrix_uniforms(source):
    """The names of a GLSL stage's matrix uniforms, in declaration order."""
    return _MATRIX_UNIFORM.findall(source)


def matrix_indices(gxp, matrix_names):
    """serialize_shader's matrix list: the GXP parameter index of each matrix uniform the compiler reported
    (compile_shader keeps SCE_SHACCCG_PARAMETERCLASS_MATRIX parameters). Every device record checked so far lists them
    in parameter-table order, which is also their declaration order; anything else is refused rather than guessed."""
    parameters = gxp_parameters(gxp)
    found = []
    for name in matrix_names:
        match = [p for p in parameters if p.name == name and p.category == CATEGORY_UNIFORM]
        if not match:
            raise ValueError("matrix uniform %s is not in the program" % name.decode())
        found.append(match[0].index)
    if found != sorted(found):
        raise ValueError("matrix uniforms are not in parameter-table order")
    return found


def interface_differences(reference, candidate):
    """How a program compiled at another optimization level differs from the reference in what the rest of the
    pipeline binds to it; [] when it binds the same way. This is the structural check Codex's O3 fragments passed
    (notes 2026-10-14-m16-offline-fragments.md, shader-audit385): the parameter dictionary (each record's name and its
    12 metadata bytes: category, type, component count, container, semantics, array size, resource index) in the same
    order, plus the program flags, buffer flags and texture-unit flags (header words at 20, 24, 28 and 32) and the
    32-byte varyings block (at 44 + the word at 44), which carries the inputs a fragment program iterates. It says
    nothing about the arithmetic: that the optimized code computes the same values is a separate, device-side check."""
    out = []
    if reference[20:36] != candidate[20:36]:
        out.append("program flags, buffer flags or texture-unit flags differ")
    def varyings(program):
        start = 44 + struct.unpack_from("<I", program, 44)[0]
        return program[start:start + 32]
    if varyings(reference) != varyings(candidate):
        out.append("varyings block differs")
    def dictionary(program):
        count, relative = struct.unpack_from("<II", program, 36)
        records = []
        for parameter in gxp_parameters(program):
            at = 40 + relative + parameter.index * PARAMETER_BYTES
            records.append((parameter.name, program[at + 4:at + PARAMETER_BYTES]))
        return records
    if dictionary(reference) != dictionary(candidate):
        out.append("parameter dictionary differs")
    return out


# The GXP header bytes in which a PC psp2cgc build and the device's SceShaccCg differ for the same Cg and options
# (checked on every offline fragment of GPU184, notes 2026-10-16-m16-offline-shader-seed.md): the compiler version
# (byte 6), an 8-byte program hash (bytes 12-19) and a compiler build stamp (bytes 108-109).
COMPILER_STAMP_BYTES = (6,) + tuple(range(12, 20)) + (108, 109)
DEVICE_COMPILER_STAMP = (0x00, 0x3A90)   # SceShaccCg in the device's libshacccg.suprx (3.5 build 13225)


def compiler_stamp(gxp):
    """(byte 6, the 16-bit word at 108): which compiler build wrote this GXP."""
    return gxp[6], struct.unpack_from("<H", gxp, 108)[0]


def without_compiler_stamp(gxp):
    out = bytearray(gxp)
    for offset in COMPILER_STAMP_BYTES:
        out[offset] = 0
    return bytes(out)
