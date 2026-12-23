"""The input fix (jet2/port/input/input_patches.py) and the timers' host edits (jet2/port/profile/timer_patches.py),
applied to Jet2's host files as the build applies them: every anchor once, in PATCH_LISTS' order. Jet2's clone is only
read (JET2, or the path below); without it the test is skipped."""
import os
import runpy
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2_HOST = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2')) / 'host'


def host_edits():
    fixes = runpy.run_path(str(PORT / 'input' / 'input_patches.py'))
    timers = runpy.run_path(str(PORT / 'profile' / 'timer_patches.py'))
    return fixes['host_edits']() + timers['host_edits']()


@unittest.skipUnless(JET2_HOST.is_dir(), 'no Jet2 clone')
class HostEdits(unittest.TestCase):
    def patched(self):
        texts = {}
        for name, old, new, count, why in host_edits():
            text = texts.get(name) or (JET2_HOST / name).read_text(encoding='latin-1')
            self.assertEqual(text.count(old), count, f'{name}: {why}')
            texts[name] = text.replace(old, new)
        return texts

    def test_a_tick_no_longer_asks_the_system_for_input_on_the_vita(self):
        texts = self.patched()
        for name, call, stamp in (('sdlwindow.cpp', 'SDL_PumpEvents()', 'refreshed'),
                                  ('pads.cpp', 'SDL_UpdateGamepads()', 'updated')):
            refresh = texts[name].split(call)[0].rsplit('Refresh() {', 1)[1]
            self.assertIn(f'#ifdef __vita__\n\tif (now - {stamp} < 100) return;', refresh, name)
            self.assertIn(f'#else\n\tif (now == {stamp}) return;', refresh, name)

    def test_the_input_log_is_off_unless_asked_for_on_the_vita(self):
        text = self.patched()['inputlog.cpp']
        self.assertIn('#ifdef __vita__\n\t\tif (env && atoi(env) != 0) StartLog();', text)

    def test_what_is_left_in_input_is_timed(self):
        texts = self.patched()
        self.assertIn('JET2_SECTION("input: gamepad update", SDL_UpdateGamepads());', texts['pads.cpp'])
        self.assertIn('JET2_SECTION("input: event pump", SDL_PumpEvents());', texts['sdlwindow.cpp'])
        self.assertIn('JET2_SECTION("input: pad", pad = LocalPad(port));', texts['input.cpp'])
        self.assertIn('JET2_SECTION("input: log", InputLogPad((int)port, *(LogPad *)&pad));', texts['input.cpp'])
        self.assertIn('JET2_BEGIN("event pump (frame)");', texts['sdlwindow.cpp'])


if __name__ == '__main__':
    unittest.main()
