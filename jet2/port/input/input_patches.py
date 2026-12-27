"""The cost of reading input on the game thread (config.PATCH_LISTS). Edits of Jet2's host files; on the Vita only.

The Vita has one pad and no keyboard or mouse. A tick reads the pad with one SceCtrl peek (vita_pad.h) in place of
SDL's gamepad layer, which is then never started, so SDL's event pump polls no joystick either. Ports 1 to 3 are
empty without a call and there is no rumble. The keys and the mouse look, which the game thread asked SDL about many
times a tick, answer "nothing" at once. The hints on the screen name the pad's buttons, never a key.

The rear touchpad's halves are the sticks' clicks (vita_pad.h). L3 is the disc's shuffle on a rail. R3 the disc leaves
alone, and Jet2 skips to the next song with it; here it turns the camera behind the player, as L does.

The input log (a recording of the pad to ux0:data/jsrf/logs, with fflush on the game thread once a second) is off
unless --env JSRF_INPUTLOG=1 asks for it.

The route player (route_glue.cpp): with --env JET2_ROUTE=<file> the first pad's state each tick is the one the route
asks for. It needs one call after the pad is read (input.cpp) and two accessors of game state that no host function
has (GAME_EDITS): the mission that runs (HostWhere's global does not follow a mission's exits) and the first
player's camera yaw (the stick is read relative to it)."""
from pathlib import Path

HEADER = (Path(__file__).resolve().parent / 'vita_pad.h').as_posix()

# Added to the game's files (shadow tree paths, applied by build/shadow.py after its own edits).
_MISSION_ACCESSOR = '''
// The mission that runs, for the route player (jet2/port/input/route_glue.cpp). Not eGLOBAL_MISSIONDIGITS34 (which
// HostWhere reads): it keeps the mission the game was started in, since a mission's exits make the next one
// without writing it (handleMssnExit).
extern "C" int HostRouteMission(int * chapter, int * mission) {
	CMission * running = g_lpActMan != NULL ? (CMission *)g_lpActMan->GetAction(eACTID_MISSION) : NULL;
	if (running == NULL) {
		return 0;
	}
	*chapter = (int)running->chapter;
	*mission = (int)running->idDigits34;
	return 1;
}
'''

_CAMERA_ACCESSOR = '''
// The first player's camera for the route player (jet2/port/input/route_glue.cpp): the stick is read relative to
// viewYaw, unless hasKeptYaw holds an older yaw for it (CPlayerInput::Exec0Default, below).
extern "C" int HostRouteCamera(int * viewYaw, int * hasKeptYaw) {
	PlayerCamera * camera = g_lpActMan != NULL ? (PlayerCamera *)g_lpActMan->GetAction(eACTID_PLAYERCAMERA_MIN) : NULL;
	if (camera == NULL) {
		return 0;
	}
	*viewYaw = (int)camera->viewYaw;
	*hasKeptYaw = camera->hasKeptYaw != 0;
	return 1;
}
'''

_CREATE = 'void __cdecl MissionCreate(UINT chapter, UINT idDigits34, BOOL alwaysFalse);\n'
_FREE_CAM = 'extern "C" int HostFreeCam(void);   // host/input.cpp\n'

GAME_EDITS = [
    ('JSRF/Mission/CMission.cpp', _CREATE, _CREATE + _MISSION_ACCESSOR, 1, 'the route player'),
    ('JSRF/Input/CPlayerInput.cpp', _FREE_CAM, _FREE_CAM + _CAMERA_ACCESSOR, 1, 'the route player'),
    # the masks' bits (PadHost.cpp, readInput): 0x100 the left trigger, 0x800 the right stick's click
    ('JSRF/Input/CPlayerInput.cpp',
     'if (g_inputs[pad].pressedButtonMask & 0x100) {\n\t\t\t\t\t\tthis->someButtonOrStateMask |= 0x400000;\n',
     'if (g_inputs[pad].pressedButtonMask & 0x900) {\n\t\t\t\t\t\tthis->someButtonOrStateMask |= 0x400000;\n', 1,
     'R3 recentres the camera'),
]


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
        # null is "the player is on a pad": the game then draws its own button pictures. Jet2 says so only after the
        # first press (s_keysLast starts true), so the first menus named keys the Vita does not have.
        first('input.cpp', 'extern "C" const char * HostKeyHint(int control)', 'return nullptr;', 'no keys in the hints'),
        first('input.cpp', 'static void MusicSkipInput(const pads::State & p)', 'return;', 'R3 skips no song'),
        ('window.cpp', 'bool HostMouseLook() { return g_options.mouseLook && g_options.freeLook; }\n',
         '#ifdef __vita__\nbool HostMouseLook() { return false; }   // jet2/port/input: no mouse\n#else\n'
         'bool HostMouseLook() { return g_options.mouseLook && g_options.freeLook; }\n#endif\n', 1, 'no mouse'),
        ('inputlog.cpp', '\t\tif (!env || atoi(env) != 0) StartLog();\n',
         '#ifdef __vita__\n\t\tif (env && atoi(env) != 0) StartLog();   // jet2/port/input: off unless asked for\n'
         '#else\n\t\tif (!env || atoi(env) != 0) StartLog();\n#endif\n', 1, 'no input log by default'),
        ('input.cpp', '#include "net.h"\n',
         '#include "net.h"\nextern "C" void RoutePad(int port, void * pad);   // jet2/port/input/route_glue.cpp\n', 1,
         'the route player'),
        ('input.cpp', '\t\tpad = LocalPad(port);\n',
         '\t\tpad = LocalPad(port);\n\t\tRoutePad((int)port, &pad);   // jet2/port/input: JET2_ROUTE\n', 1,
         'the route player'),
    ]
