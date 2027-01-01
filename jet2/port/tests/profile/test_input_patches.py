"""The Vita's input read (jet2/port/input/input_patches.py) and the timers' host edits
(jet2/port/profile/timer_patches.py), applied to Jet2's host files as the build applies them: every anchor once, in
PATCH_LISTS' order; and the route player's edits of the game's files. Jet2's clone is only read (JET2, or the path
below); without it the test is skipped."""
import os
import runpy
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))
JET2_HOST = JET2 / 'host'


def game_source(name):
    """The file the shadow tree takes for this path: the overlay's, else the decompilation's."""
    overlay = JET2 / 'src' / name
    return overlay if overlay.exists() else JET2 / 'Jet2Decomp' / 'src' / name


def game_edits():
    return runpy.run_path(str(PORT / 'input' / 'input_patches.py'))['GAME_EDITS']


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

    def test_the_pads_are_sdls_and_their_state_is_what_its_events_say(self):
        text = self.patched()['pads.cpp']
        self.assertIn('sdl_pads.h"', text)
        start = text.split('void Start() {\n', 1)[1].split('\n}\n', 1)[0]
        places = [start.index(part) for part in ('SDL_InitSubSystem(SDL_INIT_GAMEPAD)', 's_started = true;',
                                                 'SDL_AddEventWatch(sdlpads::watch, nullptr);', 'Scan();')]
        self.assertEqual(places, sorted(places))
        read = text.split('static State ReadPad(int port) {\n', 1)[1]
        now = read.index('sdlpads::Now now = { SDL_GetGamepadID(pad), port == 0 };')
        self.assertLess(read.index('Refresh();'), now)
        self.assertLess(now, read.index('now.button('))
        self.assertEqual(text.count('now.axis('), 4)
        self.assertNotIn('SDL_GetGamepadButton(', text)
        self.assertNotIn('SDL_GetGamepadAxis(', text)

    def test_the_ports_and_the_rumble_are_jet2s_own(self):
        text = self.patched()['pads.cpp']
        original = (JET2_HOST / 'pads.cpp').read_text(encoding='latin-1')
        for signature in ('State Read(int port)', 'bool Connected(int port)',
                          'bool Rumble(int port, WORD left, WORD right)', 'void Rumbling(int port)', 'void End()'):
            self.assertEqual(self.body(text, signature), self.body(original, signature), signature)

    def test_sdl_starts_again_for_a_controller_that_comes_or_goes(self):
        scan = self.body(self.patched()['pads.cpp'], 'void Scan()')
        self.assertTrue(scan.startswith('#ifdef __vita__\n\tif (sdlpads::controllers_changed()) {'))

    def test_the_vita_has_no_keyboard_or_mouse(self):
        texts = self.patched()
        self.assertTrue(self.body(texts['sdlwindow.cpp'], 'bool HostKeyDown(int key)')
                        .startswith('#ifdef __vita__\n\treturn false;'))
        self.assertIn('#ifdef __vita__\nbool HostMouseLook() { return false; }', texts['window.cpp'])

    def test_the_hints_on_the_screen_never_name_a_key_on_the_vita(self):
        text = self.patched()['input.cpp']
        self.assertTrue(self.body(text, 'extern "C" const char * HostKeyHint(int control)')
                        .startswith('#ifdef __vita__\n\treturn nullptr;'))

    def test_the_right_sticks_click_skips_no_song_on_the_vita(self):
        text = self.patched()['input.cpp']
        self.assertTrue(self.body(text, 'static void MusicSkipInput(const pads::State & p)')
                        .startswith('#ifdef __vita__\n\treturn;'))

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

    def test_the_route_player_gets_the_pad_after_it_is_read_and_before_it_is_logged(self):
        text = self.patched()['input.cpp']
        self.assertIn('extern "C" void RoutePad(int port, void * pad);', text)
        call = text.index('RoutePad((int)port, &pad);')
        self.assertLess(text.index('pad = LocalPad(port));'), call)
        self.assertLess(call, text.index('InputLogPad((int)port'))

    def test_the_route_player_reads_the_game_through_the_games_own_files(self):
        edits = [edit for edit in game_edits() if edit[-1] == 'the route player']
        self.assertEqual(len(edits), 2)
        for name, old, new, count, why in edits:
            text = game_source(name).read_text(encoding='latin-1')
            self.assertEqual(text.count(old), count, f'{name}: {why}')
            self.assertTrue(new.startswith(old), name)   # only added to, nothing of the game's replaced

    def test_the_right_sticks_click_turns_the_camera_behind_the_player_as_l_does(self):
        edits = [edit for edit in game_edits() if edit[-1] == 'R3 recentres the camera']
        self.assertEqual(len(edits), 1)
        name, old, new, count, why = edits[0]
        self.assertEqual(game_source(name).read_text(encoding='latin-1').count(old), count)
        # the left trigger is 0x100 and R3 0x800 (PadHost.cpp, readInput); what follows is the camera's bit
        self.assertIn('pressedButtonMask & 0x900) {', new)
        self.assertIn('someButtonOrStateMask |= 0x400000;', new)


if __name__ == '__main__':
    unittest.main()
