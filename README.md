# JSRF-Vita

A PlayStation Vita port of *Jet Set Radio Future* (Xbox, NTSC-U), built from source on your PC.

You need your own copy of the game. This repository holds no game data and none of the game's code.

## Where it comes from

- JSRF-Vita is based on [Jet2](https://github.com/2Jet2Set/Jet2), a source port of the game for Windows, macOS, Linux
  and Android. The build compiles your own clone of Jet2 (developed against commit `837fa76`, 2026-12-22) with small
  edits made at build time, and replaces its platform, graphics, audio-output and input layers with ours. No file of
  Jet2 is in this repository. Jet2 publishes no licence.
- Jet2 is based on [Jet2Decomp](https://github.com/2Jet2Set/Jet2Decomp) (CC0-1.0), the matching decompilation of the
  USA Xbox version. Its README credits KeybadeBlox and others'
  [JSRF-Decompilation](https://codeberg.org/KeybadeBlox/JSRF-Decompilation) for getting the decompilation started.
- This repository is not a fork on GitHub. It started as a separate project, a Windows host that ran the original Xbox
  program and replaced it piece by piece. That code was removed and is in the git history (tag
  `before-jet2-cleanup`).
- Not affiliated with or endorsed by SEGA, Smilebit or Sony.

## What it is made of

- The game and Jet2's host layer, compiled for the Cortex-A9 with clang 18, with cross-unit inlining of the game.
- Our own renderer on libgxm (`jet2/port/gxm`). Its shaders are compiled ahead of time into a shader bank.
- Our own platform layer on the Vita's kernel (`jet2/port/platform`), audio output, input and Direct3D device thread.
- VitaSDK: its headers, linker and libraries, and SDL3.
- Sony's shader compiler, `psp2cgc`, which builds the shader bank. Nothing of Sony's SDK is linked into the program.
- [doctest](https://github.com/doctest/doctest) (a submodule) for the unit tests.

## State

Work in progress. It is run and measured on a development kit with CapUnlocker, at 960x544.

- **Speed.** Fourteen stages were skated and boosted through for about 35 seconds each. All of them average 59.9 or 60
  frames a second, and the slowest second of a stage has 58 to 60. The heaviest are 99th Street, the Skyscraper district
  and the market of Dogenzaka Hill.
- **Pauses.** Loading a stage, the first seconds in it and a change of mission still have longer frames. The first time
  an effect is seen, one frame can take about 30 ms.
- **Slower frames do not slow the game.** Its logic runs at 60 ticks a second. When a frame takes longer, up to three
  ticks run before the next one is drawn, so the game keeps its speed down to 20 frames a second.
- **Not tried yet.** The story has not been played from start to end. The port has not run on a PlayStation TV, so
  neither its controllers and their rumble nor the versus modes for two to four players have been seen. No speed was
  measured without CapUnlocker.

## What you need

To build the program, on Linux or in WSL on Windows:

- [VitaSDK](https://vitasdk.org) at `/usr/local/vitasdk` (or `VITASDK`), with SDL3.
- clang 18 and LLVM 18's libLTO (`/usr/lib/llvm-18/lib`), and Python 3.
- A clone of Jet2 with its Jet2Decomp submodule, outside this repository.
- The headers of the Xbox SDK (XDK 4361), from your own installation. Jet2 needs them too.

To build the shader bank:

- g++ and Python 3 on Linux or WSL, for the shader sources.
- On Windows, `psp2cgc` of PSP2 SDK 3.5.0, build 13276, with `psp2cgnm` beside it (the builder refuses another
  compiler), and Python 3.

On the Vita:

- A Vita that runs homebrew (HENkaku or its successors), or a development kit, which is what the port is tested on.
- CapUnlocker is optional. With it the port uses the fourth core, and the Direct3D device layer runs on a thread of
  its own. Without it the sound mixer and the worker threads share core 2 and the device layer runs on the game thread,
  which is slower.

## Build the shader bank

The shader bank goes into the package, so it is built first. It is made from the game's and Jet2's shaders, so both
output folders must be outside the repository.

```bash
git clone https://github.com/SonicMastr/JSRF-Vita.git
git clone --recursive https://github.com/2Jet2Set/Jet2.git
git -C Jet2 checkout 837fa76
git -C Jet2 submodule update --init --recursive
cd JSRF-Vita
# Linux or WSL: write the HLSL of the shaders
python3 tools/jet2shaders/generate.py --jet2 ../Jet2 --out /mnt/c/jsrf-shaders
```

```powershell
# Windows: compile it
python tools\jet2shaders\build_bank.py --hlsl C:\jsrf-shaders\hlsl --out C:\jsrf-bank --psp2cgc <path to psp2cgc.exe>
```

This writes `C:\jsrf-bank\bank.jet2gxm`. A shader the bank lacks is listed on the Vita in
`ux0:data/jsrf/save/shader_misses.txt`; build the bank again with `--misses <that file>` to add it.

A new version of the port needs a new bank: the bank finds a shader by its text, and the port's own programs
change with it. A program the bank lacks draws with a stand-in that does something else (the boost keeps the game's
own two draws instead).

## Build the program

```bash
# put the XDK 4361's headers in ../xdk/include (beside the Jet2 clone), or name their folder in XDK_INCLUDE
JET2=../Jet2 JET2_SHADER_BANK=/mnt/c/jsrf-bank/bank.jet2gxm bash scripts/jet2_port_build.sh
```

The results are in `$HOME/.cache/jet2-port` (`JET2_PORT_BUILD`): `JSRF-Vita.vpk`, the package to install, with the
shader bank in it; `eboot.bin` and `bank.jet2gxm`, the same for a development kit (keep them in one folder); and
`link/jet2.elf`, unstripped. Without `JET2_SHADER_BANK` only the program is built, not the package. The icon,
start-up picture and LiveArea come from [`livearea/`](livearea); `JET2_LIVEAREA` names another folder with a `sce_sys`
folder of your own. The head of `scripts/jet2_port_build.sh` lists the other variables.

The bank's programs are made from the game's shaders, so a package holds something of the game, though none of its
files. Neither is committed to this repository; the finished package is on its releases page.

## Prepare the game files

On Windows, start `PrepareGame.exe` from the releases page, or double-click `tools\prepare_game\PrepareGame.cmd`, which
builds it. Choose your own disc image or its extracted folder, then your Vita's memory card (or any folder), and press
Copy files. The program checks that it is the right game, copies what the port reads and reads every file back.
[tools/prepare_game/README.md](tools/prepare_game/README.md) has the details and the command line.

## Install and run

On the Vita, `ux0:data/jsrf/` holds:

| File | What it is |
|---|---|
| `game/default.xbe`, `game/Media/` | your game files |
| `jet2.cfg` | optional: the port's options, one `--name value` a line ([an example](jet2/port/jet2.cfg)) |

The options are listed at the head of `jet2/port/host/platform_main.cpp`, and `jet2/port/README.md` explains some of
them.

Install `JSRF-Vita.vpk` with VitaShell and start its bubble. On a development kit, `eboot.bin` runs without installing.
If the port closes right after the start, the last lines of `ux0:data/jsrf/platform.log` say why: a missing game file, for
example.

Builds before 2026-12-24 copied the disc files they read to `ux0:data/jsrf/cache/Media`. Nothing reads those copies now: if
you ran one, everything in that folder but `Mark` may be deleted. `ux0:data/jsrf/bank.jet2gxm` is not read any more
either: the shader bank is in the package.

Saves go to `ux0:data/jsrf/save` and the log to `ux0:data/jsrf/jet2.log`. Two kinds of line in the log to know:

- `THE GAME STOPPED ITSELF`: the game did what it does for a damaged disc, because a file took more than 15 seconds or a
  sound stream failed. The picture stands still, or stays black during a load, until you close the application. Nothing
  crashed, so there is no core dump.
- `sound: stream <file>`: a music or voice stream is in trouble. The line says how (it ended, could not be opened, had no
  data for 2 s, was served too late, or was stopped by the sound library's own checks), with its status, error code and
  age.

## Controls

The Vita's buttons are the buttons of the Xbox controller the game was made for:

| Vita | Xbox |
|---|---|
| Cross, Circle, Square, Triangle | A, B, X, Y |
| L, R | left trigger, right trigger |
| Start, Select | Start, Back |
| Directional buttons, left stick, right stick | the same |
| Rear touchpad, left half | left stick pressed in: the shuffle, while you skate |
| Rear touchpad, right half | right stick pressed in: the camera turns behind your character, as with L |

On a PlayStation TV the wireless controllers (DualShock 3 and 4) are read through SDL3:

- Up to four of them play, each its own player. One may be switched on or off while the game runs.
- The buttons are as above, with L1 and L2 the left trigger, R1 and R2 the right one. L3 and R3 are the sticks pressed
  in.
- They rumble. Vibration in the settings turns that off.

The Xbox controller's White and Black buttons are on neither.

The game's texts name the Vita's buttons: where the disc says "the A button", the port says "the Cross button", and
where it has you click the left thumbstick for a shuffle, "the Left Rear Touchpad". On a PlayStation TV, where the stick
does press in, that text is the disc's. The pictures of the buttons, beside YES and NO for example, show the Vita's
symbols: they are in [`buttons/`](buttons), and PrepareGame puts them into your copied game files. For files copied
another way the port draws the same ones itself.

Triangle opens the settings on the title, on the pause screen and in the garage. They are Jet2's, without Mouse
Sensitivity, Fullscreen, Update Rate, VSync, HDR, Anisotropic Filtering and custom music, and start at values made for
the Vita: 960x544, the Xbox's draw distances, no anti-aliasing and Freelook off. Freelook lets the right stick turn the
camera round your character. Until you turn it on, the stick does what it does on the Xbox. Your choices are kept in
`ux0:data/jsrf/jsrf.ini`.

- Longer draw distances cost speed. A lower resolution or render scale gains some and is scaled up to the screen; the
  render scale goes no higher than 100%.
- Anti-aliasing is off or 2x, which smooths the edges of the 3D picture and changes at once. It costs GPU time: the
  heaviest places, such as the Skyscraper District, fall below 60 frames a second with it.
- Vibration only does something on a PlayStation TV: a Vita has no motor.

A European (PAL) disc has more languages. With one the game starts in the language of the Vita's settings when that is
French, German, Spanish or Italian, else in English. A line in `ux0:data/jsrf/jsrf.ini` chooses another: `language=1` is
English, 2 French, 3 German, 4 Spanish, 5 Italian. Nobody has reported trying the port with such a disc yet, and its
texts may still name the Xbox's buttons.

## Checks

The tests run in Linux or WSL and need the doctest submodule (`git submodule update --init external/doctest`). Set
`JET2` to your Jet2 clone for the ones that compile Jet2's code beside ours. From the repository root:

```bash
export JET2=/path/to/Jet2
bash jet2/port/tests/<suite>/run.sh   # audio bank calls device device_cost digest game mem music platform profile ring runs sink
bash jet2/port/tests/calls/run_py.sh
python3 -m unittest discover -s jet2/port/tests/build -p 'test_*.py'
python3 -m unittest discover -s tools/jet2shaders -p 'test_*.py'
python3 -m unittest discover -s tools/razor -p 'test_*.py'
python3 -m unittest discover -s tools/vita -p 'test_*.py'
```

Most suites end with a compile for the Vita when VitaSDK is installed. `jet2/port/asm_diff` checks the NEON engine code
against the game's original x86 assembly.

For performance work, `tools/razor` reads Razor CPU captures, `scripts/razor_gpu_trace_settings.ps1` and
`scripts/razor_hud_settings.ps1` write the HUD settings of a Razor capture, and `tools/vita/coredump.py` reads a Vita
core dump.

## Thanks

- Arielxflores, for the LiveArea art: the icon, the start-up picture and the LiveArea in [`livearea/`](livearea).

## More

[AGENTS.md](AGENTS.md) holds the rules for working on the code. `docs/superpowers/` holds the designs, plans and notes,
including those of the earlier Windows host.
