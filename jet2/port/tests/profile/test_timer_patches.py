"""jet2/port/profile/timer_patches.py's rewrites, on sample text shaped like the game's traversals."""
import runpy
import unittest
from pathlib import Path

PATCHES = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'profile' / 'timer_patches.py'))
calls = PATCHES['time_actor_calls']
sorts = PATCHES['time_draw_sorts']


class ActorCalls(unittest.TestCase):
    def test_each_virtual_call_on_the_actor_is_timed(self):
        text = ('\t\t\tlpAct->Exec0Default();\n'
                '\t\t\t{ HostDrawScope scope(lpAct); lpAct->DrawListDefault(drawArg1); }\n'
                '\t     if (lpMan->m_bEvent) lpAct->DrawListEvent(phase);\n\telse lpAct->DrawListDefault(phase);\n')
        out, count = calls(text)
        self.assertEqual(count, 4)
        self.assertIn('\t\t\tJET2_ACTOR(lpAct, lpAct->Exec0Default());\n', out)
        self.assertIn('{ HostDrawScope scope(lpAct); JET2_ACTOR(lpAct, lpAct->DrawListDefault(drawArg1)); }', out)
        self.assertIn('if (lpMan->m_bEvent) JET2_ACTOR(lpAct, lpAct->DrawListEvent(phase));\n\telse ', out)

    def test_other_calls_are_left_alone(self):
        text = '\t\t\tlpAct->drawTreeDefault1();\n\t\t\tlpAct->m_lpChild->recursiveExec0Default();\n'
        self.assertEqual(calls(text), (text, 0))

    def test_the_draw_list_sort_is_a_part_of_its_own(self):
        out, count = sorts('\t\tg_lpActMan->sortDrawList();\n')
        self.assertEqual((out, count), ('\t\tJET2_SECTION("draw list sort", g_lpActMan->sortDrawList());\n', 1))


if __name__ == '__main__':
    unittest.main()
