#!/usr/bin/env python3
"""build/x86_float_casts.py on what clang writes with the game's own flags. Run in WSL with clang 18:

    python3 jet2/port/tests/build/test_x86_float_casts.py

The small unit is compiled to IR as compiler.compile_game_unit does, rewritten, compiled for this PC and run: the
rewritten IR says what the ARM code computes, whatever machine it is compiled for."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import flags  # noqa: E402
import x86_float_casts  # noqa: E402

ARM = ['--target=armv7a-none-eabihf', '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard']
# the game's flags without those that only the Vita's target knows
FOR_THIS_PC = [f for f in flags.COMMON if f not in flags.ARM_SPEED and f not in ('-mms-bitfields', '-femulated-tls')]

UNIT = r"""
#include <stdio.h>
#define KEEP __attribute__((noinline))
KEEP unsigned to_u32(float x) { return (unsigned)x; }
KEEP unsigned to_u32_d(double x) { return (unsigned)x; }
KEEP unsigned short to_u16(float x) { return (unsigned short)x; }
KEEP unsigned char to_u8(float x) { return (unsigned char)x; }
KEEP short to_s16(float x) { return (short)x; }
KEEP short to_s16_d(double x) { return (short)x; }
KEEP int to_s32(float x) { return (int)x; }
/* A menu that fades in as the game writes it: the step is the unsigned form of a negative float. The counter is in
   memory, as the menu's is: a value clang knows would be folded, clamped, before the pass sees it. */
KEEP int ticks_to_fade_in(unsigned* alpha) {
    int ticks = 0;
    while (*alpha < 0xFA && ticks < 1000) { *alpha -= (unsigned)((float)(0xFF - *alpha) * -0.5f); ticks++; }
    return ticks;
}
int main(void) {
    unsigned alpha = 0;
    printf("%u %u %u %u ", to_u32(-1.0f), to_u32(-127.5f), to_u32(5.9f), to_u32(3000000000.0f));
    printf("%u %u ", to_u32_d(-2.0), to_u32_d(4294967295.0));
    printf("%d %d %d ", to_u16(-1.0f), to_u16(-32768.0f), to_u16(65535.0f));
    printf("%d %d %d ", to_u8(-1.0f), to_u8(255.9f), to_u8(256.0f));
    printf("%d %d %d ", to_s16(40000.0f), to_s16(-3.5f), to_s16_d(-40000.0));
    printf("%d %d\n", to_s32(-7.9f), ticks_to_fade_in(&alpha));
    return 0;
}
"""
# What a 32-bit or 64-bit signed truncation gives when the code keeps its low bits, as the XBE's _ftol does.
EXPECTED = ('4294967295 4294967169 5 3000000000 4294967294 4294967295 65535 32768 65535 255 255 0 -25536 -3 25536 '
            '-7 6')


class X86FloatCasts(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.out = Path(folder.name)

    def ir_of(self, source, options):
        (self.out / 'unit.c').write_text(source)
        subprocess.run(['clang', *options, '-emit-llvm', '-S', self.out / 'unit.c', '-o', self.out / 'unit.ll'],
                       check=True)
        return self.out / 'unit.ll'

    def rewritten(self, ir):
        fixed = self.out / 'fixed.ll'
        subprocess.run([sys.executable, BUILD / 'x86_float_casts.py', ir, fixed], check=True)
        return fixed

    def test_the_rewritten_code_computes_what_the_xbox_did(self):
        fixed = self.rewritten(self.ir_of(UNIT, FOR_THIS_PC))
        subprocess.run(['clang', '-w', '-Xclang', '-disable-llvm-passes', '-x', 'ir', fixed, '-o', self.out / 'unit'],
                       check=True)
        printed = subprocess.run([self.out / 'unit'], capture_output=True, text=True, check=True).stdout
        self.assertEqual(printed.split(), EXPECTED.split())

    def test_every_conversion_of_the_vitas_ir_is_rewritten_and_it_compiles(self):
        source = UNIT.replace('#include <stdio.h>', 'int printf(const char*, ...);')
        fixed = self.rewritten(self.ir_of(source, [*ARM, *flags.COMMON]))
        text = fixed.read_text()
        self.assertNotRegex(text, r'call .*@llvm\.fpto[us]i\.sat\.i(8|16)\.')
        self.assertRegex(text, r'fcmp oge float')
        subprocess.run(['clang', *ARM, '-w', '-O2', '-flto=thin', '-c', '-x', 'ir', fixed, '-o', self.out / 'unit.bc'],
                       check=True)

    def test_a_conversion_the_pass_does_not_know_stops_the_build(self):
        for line in ('  %3 = fptoui float %2 to i32\n',   # clang without -fno-strict-float-cast-overflow
                     '  %3 = fptosi float %2 to i16\n',
                     '  %3 = call <4 x i32> @llvm.fptoui.sat.v4i32.v4f32(<4 x float> %2)\n',
                     '  %3 = call i64 @llvm.fptoui.sat.i64.f32(float %2)\n'):
            with self.subTest(line=line), self.assertRaises(x86_float_casts.UnknownConversion):
                x86_float_casts.rewrite([line])

    def test_signed_32_bit_conversions_are_left_as_they_are(self):
        lines = ['  %3 = tail call noundef i32 @llvm.fptosi.sat.i32.f32(float %2), !dbg !9\n',
                 'declare i32 @llvm.fptosi.sat.i32.f32(float) #1\n']
        self.assertEqual(x86_float_casts.rewrite(lines), (lines, 0))


if __name__ == '__main__':
    unittest.main()
