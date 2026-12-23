"""The cost of reading input on the game thread (config.PATCH_LISTS). Edits of Jet2's host files; on the Vita only.

Jet2 asks the system for the keyboard, the mouse and the pads up to once a millisecond, so that 240 Hz logic ticks
see fresh input. The Vita build runs 60 Hz logic, and device.cpp's Present already pumps SDL's events once a frame
(HostPumpMessages), which updates the pads (SDL_UpdateJoysticks). So a tick reads SDL's state as of that pump. The
system is still asked every 100 ms, for a loop that reads input without presenting.

The input log (a recording of the pad to ux0:data/jsrf/logs, with fflush on the game thread once a second) is off
unless --env JSRF_INPUTLOG=1 asks for it."""

VITA = '#ifdef __vita__\n'


def host_edits():
    return [
        ('sdlwindow.cpp', '\tif (now == refreshed) return;\n',
         f'{VITA}\tif (now - refreshed < 100) return;   // jet2/port/input: the frame\'s pump keeps it\n'
         '#else\n\tif (now == refreshed) return;\n#endif\n', 1, 'no event pump each tick'),
        ('pads.cpp', '\tif (now == updated) return;\n',
         f'{VITA}\tif (now - updated < 100) return;   // jet2/port/input: the frame\'s pump updates the pads\n'
         '#else\n\tif (now == updated) return;\n#endif\n', 1, 'no pad update each tick'),
        ('inputlog.cpp', '\t\tif (!env || atoi(env) != 0) StartLog();\n',
         f'{VITA}\t\tif (env && atoi(env) != 0) StartLog();   // jet2/port/input: off unless asked for\n'
         '#else\n\t\tif (!env || atoi(env) != 0) StartLog();\n#endif\n', 1, 'no input log by default'),
    ]
