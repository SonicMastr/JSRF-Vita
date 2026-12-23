"""jet2/port/game/game_patches.py's edits: the texture-change rewrite on sample text shaped like the game's draw code,
and the gamma ramp edit on the clone's file."""
import os
import runpy
import unittest
from pathlib import Path

PATCHES = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'game' / 'game_patches.py'))
once = PATCHES['ask_for_texture_once']

JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))
# the game file the build compiles: Jet2's overlay over the decompiled one
ACTMAN = JET2 / 'src' / 'JSRF' / 'Event' / 'ActMan.cpp'

CHANGE = ('\t\tif (g_texIndexPerStage[0] != slots->getTexIndex(part->name)) {\n'
          '\t\t\tg_texIndexPerStage[0] = slots->getTexIndex(part->name);\n'
          '\t\t\tg_pMGameGLInterface->setTextureByIndex(0, slots->getTexIndex(part->name));\n'
          '\t\t}\n')


class TextureOnce(unittest.TestCase):
    def test_the_index_is_asked_once_and_used_three_times(self):
        text, count = once('before\n' + CHANGE + 'after\n')
        self.assertEqual(count, 1)
        self.assertEqual(text.count('slots->getTexIndex(part->name)'), 1)
        self.assertIn('const int jet2_texture = slots->getTexIndex(part->name);', text)
        self.assertIn('if (g_texIndexPerStage[0] != jet2_texture) {', text)
        self.assertIn('setTextureByIndex(0, jet2_texture);', text)
        self.assertTrue(text.startswith('before\n\t\t{\n') and text.endswith('}\nafter\n'))

    def test_a_plain_variable_is_left_alone(self):
        plain = CHANGE.replace('slots->getTexIndex(part->name)', 'index')
        self.assertEqual(once(plain), (plain, 0))

    def test_a_change_with_an_else_is_left_alone(self):
        branched = CHANGE + '\t\telse {\n\t\t}\n'
        self.assertEqual(once(branched), (branched, 0))

    def test_the_stores_must_be_of_what_was_compared(self):
        other = CHANGE.replace('g_texIndexPerStage[0] = slots->getTexIndex(part->name)',
                               'g_texIndexPerStage[0] = slots->getTexIndex(other->name)')
        self.assertEqual(once(other), (other, 0))


@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class GammaRamp(unittest.TestCase):
    def test_the_vita_build_leaves_the_ramp_out_of_the_tick(self):
        text = ACTMAN.read_text(encoding='latin-1')   # universal newlines: LF, as in the shadow tree
        edits = [edit for edit in PATCHES['GAME_EDITS'] if edit[0] == 'JSRF/Event/ActMan.cpp']
        self.assertEqual(len(edits), 1)
        _, old, new, count, _ = edits[0]
        self.assertEqual((text.count(old), count), (1, 1))
        before, rest = text.replace(old, new).split('#ifndef __vita__\n', 1)
        guarded, after = rest.split('#endif\n', 1)
        self.assertEqual(guarded, old)
        for call in ('setGammaRampChannel(', 'commitGammaRamp()'):
            self.assertIn(call, guarded)
            self.assertNotIn(call, before + after)


if __name__ == '__main__':
    unittest.main()
