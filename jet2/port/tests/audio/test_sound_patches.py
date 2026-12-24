#!/usr/bin/env python3
"""The port's edits of Jet2's host/sound.cpp (audio/sound_patches.py), applied to the clone's file after the build's own
(build/edits.py): every anchor of the whole list must occur as often as it says, and the mixer keeps a voice's decoded
block and its pitch step (audio/voice_cache.h). Jet2's text is read from the clone (JET2) at run time and stays in
memory: it has no licence, so nothing of it is written anywhere.

    JET2=<clone> python3 test_sound_patches.py
"""
import os
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True  # no __pycache__ beside the port's sources

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / 'audio'))
sys.path.insert(0, str(PORT / 'build'))
sys.path.insert(0, str(PORT / 'device'))
import check_patches  # noqa: E402  (its way of reading a file and applying a list is the device check's)
import sound_patches  # noqa: E402

JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))


def block(text, first_line, last_line='\n}\n'):
    """The text of the function or struct that starts with first_line, up to the line that closes it."""
    start = text.index(first_line)
    return text[start:text.index(last_line, start)]


@unittest.skipUnless((JET2 / 'host' / sound_patches.FILE).is_file(), f'no Jet2 clone at {JET2} (set JET2)')
class SoundPatches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        edits = [edit for edit in check_patches.build_host_edits() if edit[0] == sound_patches.FILE]
        edits += sound_patches.host_edits()
        files = {sound_patches.FILE: check_patches.read(JET2 / 'host', sound_patches.FILE)}
        cls.errors = []
        check_patches.apply(files, edits, 'build, sound', cls.errors)
        cls.text = files[sound_patches.FILE]

    def expect(self, part, piece, times=1):
        """`piece` occurs `times` times in `part`. A failure names the piece alone: `part` is Jet2's text."""
        self.assertEqual(part.count(piece), times, f'occurrences of {piece!r}')

    def test_every_anchor_of_the_list_matches(self):
        self.assertEqual(self.errors, [])

    def test_the_header_is_included(self):
        self.expect(self.text, '#include "../audio/voice_cache.h"\n')

    def test_a_voice_has_both_fields(self):
        voice = block(self.text, 'struct Buffer {\n', '\n};\n')
        self.expect(voice, 'jet2audio::DecodedFrom decodedFrom;')
        self.expect(voice, 'jet2audio::PitchStep pitchStep;')

    def test_the_decoder_remembers_its_source_bytes(self):
        decode = block(self.text, 'void DecodeBlock(Buffer & b, long long block) {\n')
        self.expect(decode, 'remember(')
        self.expect(decode, '\tb.decodedFrom.remember(source, b.channels);\n')

    def test_the_mixer_keeps_the_block_and_the_step(self):
        mix = block(self.text, 'void MixVoice(')
        # the one reset left is the one for bytes that changed; none is unconditional
        self.expect(mix, '\n\tb.block = -1;', 0)
        self.expect(mix, 'b.block = -1')
        self.expect(mix, '\tif (!b.decodedFrom.still(b.data, b.bytes, b.block, b.channels)) b.block = -1;\n')
        self.expect(mix, 'decodedFrom.still(')
        self.expect(mix, 'pow(2.0, b.pitchRegister', 0)
        self.expect(mix, 'pitchStep.of(')

    def test_the_resampler_takes_its_size_from_resampler_h(self):
        self.expect(self.text, 'constexpr int SINC_PHASES = jet2audio::RESAMPLER_PHASES, HISTORY = 512;')
        self.expect(self.text, 'constexpr int KERNEL_TAPS = jet2audio::RESAMPLER_TAPS;')
        kernel = block(self.text, 'const Kernel & KernelFor(double step) {\n')
        self.expect(kernel, '\tk.half = jet2audio::ResamplerHalf(KERNEL_TAPS, stretch);\n')

    def test_a_volume_register_is_computed_once(self):
        gain = block(self.text, 'float Attenuation(WORD value) {\n')
        self.expect(gain, 'return gains.of(value);')
        self.expect(gain, 'powf(', 0)

    def test_the_play_cursors_read_ahead_keeps_its_pow(self):
        # the game calls it, not the mixer
        self.expect(self.text, 'pow(2.0, b->pitchRegister / 4096.0) * BLOCK')


if __name__ == '__main__':
    unittest.main(verbosity=2)
