"""jet2/port/game/game_patches.py's texture-change rewrite, on sample text shaped like the game's draw code."""
import runpy
import unittest
from pathlib import Path

PATCHES = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'game' / 'game_patches.py'))
once = PATCHES['ask_for_texture_once']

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


if __name__ == '__main__':
    unittest.main()
