"""The Vita's input read (jet2/port/input/input_patches.py) and the timers' host edits
(jet2/port/profile/timer_patches.py), applied to Jet2's host files as the build applies them: every anchor once, in
PATCH_LISTS' order. Jet2's clone is only read (JET2, or the path below); without it the test is skipped."""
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

    def body(self, text, signature):
        """The first lines of the function with this signature."""
        return text.split(signature + ' {\n', 1)[1][:200]

    def test_a_pad_is_read_from_sce_ctrl_on_the_vita(self):
        text = self.patched()['pads.cpp']
        self.assertIn('vita_pad.h"', text)
        for signature, vita in (('void Start()', 'vitapad::start();\n\treturn;'),
                                ('State Read(int port)', 'return vitapad::read(port);'),
                                ('bool Connected(int port)', 'return port == 0;'),
                                ('bool Rumble(int port, WORD left, WORD right)', 'return port == 0;')):
            self.assertTrue(self.body(text, signature).startswith(f'#ifdef __vita__\n\t{vita}'), signature)

    def test_the_vita_has_no_keyboard_or_mouse(self):
        texts = self.patched()
        self.assertTrue(self.body(texts['sdlwindow.cpp'], 'bool HostKeyDown(int key)')
                        .startswith('#ifdef __vita__\n\treturn false;'))
        self.assertIn('#ifdef __vita__\nbool HostMouseLook() { return false; }', texts['window.cpp'])

    def test_the_input_log_is_off_unless_asked_for_on_the_vita(self):
        text = self.patched()['inputlog.cpp']
        self.assertIn('#ifdef __vita__\n\t\tif (env && atoi(env) != 0) StartLog();', text)

    def test_the_parts_of_the_input_read_are_timed(self):
        texts = self.patched()
        text = texts['input.cpp']
        self.assertIn('JET2_SECTION("input: pad", pad = LocalPad(port));', text)
        self.assertIn('JET2_SECTION("input: log", InputLogPad((int)port, *(LogPad *)&pad));', text)
        read = text.split('JET2_BEGIN("input: pad read");\n', 1)[1].split('JET2_END();', 1)[0]
        self.assertIn('pads::Read((int)port)', read)
        keys = text.split('JET2_BEGIN("input: keys and mouse");\n', 1)[1].split('JET2_END();', 1)[0]
        self.assertIn('Keyboard(pad);\n\t\tMouse(pad);', keys)
        self.assertIn('JET2_BEGIN("event pump (frame)");', texts['sdlwindow.cpp'])


if __name__ == '__main__':
    unittest.main()
