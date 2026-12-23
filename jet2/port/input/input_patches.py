"""The cost of reading input on the game thread (config.PATCH_LISTS). Edits of Jet2's host files; on the Vita only.

The Vita has one pad and no keyboard or mouse. A tick reads the pad with one SceCtrl peek (vita_pad.h) in place of
SDL's gamepad layer, which is then never started, so SDL's event pump polls no joystick either. Ports 1 to 3 are
empty without a call and there is no rumble. The keys and the mouse look, which the game thread asked SDL about many
times a tick, answer "nothing" at once.

The input log (a recording of the pad to ux0:data/jsrf/logs, with fflush on the game thread once a second) is off
unless --env JSRF_INPUTLOG=1 asks for it."""
from pathlib import Path

HEADER = (Path(__file__).resolve().parent / 'vita_pad.h').as_posix()


def first(name, signature, code, why):
    """An edit that makes code, on the Vita, the first lines of the function with this signature."""
    old = signature + ' {\n'
    return (name, old, f'{old}#ifdef __vita__\n\t{code}   // jet2/port/input\n#endif\n', 1, why)


def host_edits():
    return [
        ('pads.cpp', '#include "pads.h"\n', f'#include "pads.h"\n#include "{HEADER}"   // jet2/port/input\n', 1,
         'the pad read from SceCtrl'),
        first('pads.cpp', 'void Start()', 'vitapad::start();\n\treturn;', "SDL's gamepads never started"),
        first('pads.cpp', 'State Read(int port)', 'return vitapad::read(port);', 'the pad read from SceCtrl'),
        first('pads.cpp', 'bool Connected(int port)', 'return port == 0;', 'one pad'),
        first('pads.cpp', 'bool Rumble(int port, WORD left, WORD right)', 'return port == 0;', 'no rumble motors'),
        first('sdlwindow.cpp', 'bool HostKeyDown(int key)', 'return false;', 'no keyboard or mouse buttons'),
        ('window.cpp', 'bool HostMouseLook() { return g_options.mouseLook && g_options.freeLook; }\n',
         '#ifdef __vita__\nbool HostMouseLook() { return false; }   // jet2/port/input: no mouse\n#else\n'
         'bool HostMouseLook() { return g_options.mouseLook && g_options.freeLook; }\n#endif\n', 1, 'no mouse'),
        ('inputlog.cpp', '\t\tif (!env || atoi(env) != 0) StartLog();\n',
         '#ifdef __vita__\n\t\tif (env && atoi(env) != 0) StartLog();   // jet2/port/input: off unless asked for\n'
         '#else\n\t\tif (!env || atoi(env) != 0) StartLog();\n#endif\n', 1, 'no input log by default'),
    ]
