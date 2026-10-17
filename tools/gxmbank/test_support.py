"""Synthetic stand-ins for the compiler's and the analyser's output, for test_gxmbank.py. Nothing here is game data."""
import struct

import gxmbank as gb


def make_test_gxp(profile, seed=b'', size=300):
    """A byte string that passes gxmbank.check_gxp: the header fields the pinned compiler writes, then filler that
    depends on `seed` so different programs differ."""
    body = bytearray(size)
    body[:4] = gb.GXP_MAGIC
    body[4:8] = gb.GXP_VERSION_BYTES
    struct.pack_into('<I', body, gb.GXP_SIZE_OFFSET, size - 2)         # the file is the size rounded up to 4
    body[gb.GXP_TYPE_OFFSET] = 0x19 if profile == 'sce_vp_psp2' else 0x18
    for i, byte in enumerate(seed[:size - 0x40]):
        body[0x40 + i] = byte
    return bytes(body)


def make_test_sdb(profile, level, options, varyings=()):
    """The parts of psp2cgc's -xmlsdb output the builder reads."""
    fastmath = 'false' if '-nofastmath' in options else 'true'
    lines = ['<?xml version="1.0" encoding="utf-8"?>',
             '<sdb xmlns="http://sce/sdb">',
             '  <compileOptions>',
             '    <option name="profile" value="%s"/>' % profile,
             '    <option name="optimizationlevel" value="%d"/>' % level,
             '    <option name="fastmath" value="%s"/>' % fastmath,
             '    <option name="fastprecision" value="%s"/>' % ('true' if '-fastprecision' in options else 'false'),
             '    <option name="warningsaserrors" value="false"/>',
             '  </compileOptions>',
             '  <resourceInfo>']
    lines += ['    <varying symbolName="v%d" semantic="%s" declID="%d"/>' % (i, name, i) for i, name in enumerate(varyings)]
    lines += ['  </resourceInfo>', '</sdb>', '']
    return chr(10).join(lines)


def make_test_perf(cycles=20, mode='parallel', pas=8, temps=2, sas=30, branches=0, lda=0):
    """psp2shaderperf -disasm output with the requested numbers."""
    lines = ['Total estimated cost: %g cycles, %s mode' % (cycles, mode),
             'Register count: %d PAs, %d temps, %d SAs *' % (pas, temps, sas),
             'Texture reads:  0 non-dependent, dependent: 0 unconditional, 0 conditional', '',
             'High level analysis:', 'No warnings.', '',
             '* Please refer to the Razor documentation.', '', 'Primary program:']
    number = 0
    for _ in range(branches):
        lines.append(' %d : !p0 br              #%d' % (number, number + 1))
        number += 1
    for _ in range(lda):
        lines.append(' %d :     lda32.fetch4    r0, [pa4, 0x0]' % number)
        number += 1
    lines.append(' %d :     mov.f32         o0.xy, pa0.xy' % number)
    return chr(10).join(lines) + chr(10)
