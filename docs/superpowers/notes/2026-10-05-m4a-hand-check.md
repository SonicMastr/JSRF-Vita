# M4a hand check (spec M4a §1 criterion 3)

Run at commit `2c04830` (`win-x86-debug`, Windows 11) plus the fix-round commit, on a machine where no gamepad was
known to be attached. **No image of the game is committed** (AGENTS rule 3); what the window showed is described in
words only, and the probed frames were deleted.

**Result.** The keyboard navigation from the logos into the GG's Garage was verified with **injected key presses**
(real keyboard events through `SendInput`, see below), not by a person at the keyboard. A **human visual look and a
gamepad check are still pending**; the rest of the keys (arrows, W/A/S/D, I/J/K/L, Backspace, Shift, Q/E, X/C/V) were
not exercised in the game.

## Injected-key run (`scripts/live_keys_check.ps1`)

The script starts `jsrf.exe` with **live input** (no `--input-script`), a visible window, a fresh `--userdata`,
`--run-for 75`, `--record` and `--probe-dir` to a temp folder. It brings the window to the foreground (an Alt tap, then
`SetForegroundWindow`; it checks the foreground window before every tap, so only the Alt tap that requests focus can reach another window)
and sends key taps with `SendInput` (virtual key plus scan code, 150 ms down): **Enter** every 1.7 s from 25 s into the
run until the log shows the g_park BGM open, then **Z** about once a second. Enter is the keyboard's START and Z its A
(README, Input).

Two runs (one with an earlier copy of the script, one with the committed script):

- the window handle was found 1 s in (title `JSRF`); the window took the foreground every time (both runs: 38 taps
  sent, none skipped for lack of focus);
- the log had `input: source live`, `input: recording to ...` and `input: port 0 connected`, no `TRAP` and no `CRASH`,
  and the process ended by `--run-for` with exit code 0;
- the stage marker came in order: `g_park.adx` opened at 42.3 s, then the Partition5 first reads of `mssn0101.bin`
  (43.5 s) and `Stg00_.bin` (44.0 s); the Enter taps had started at 25 s, so START taps reached New Game through the
  title menu without a script;
- the recording the host wrote from what the game polled holds 77 changes: `START` presses (the first at poll 1413 in
  the committed-script run, 1421 in the first run), most held 9 to 10 polls, then `A` presses about every 61 polls from
  poll 2817 on. So Enter reached the game as START and Z as A, through the keyboard path of `LiveInput` and xplat;
- probe frames 3300 and 3700 (taken after the stage marker, 100% of pixels different from the clear colour, 44-46k
  colours): the window showed the game world, not a menu or a talk box. A green-haired skater in a blue jacket and
  yellow skates, seen from behind, on a chequered street with an elevated railway on the right, a rail in front, and
  the HUD at the top right (a yellow health bar, a red spray can and a counter). In the frame at 3300 the skater
  appeared to be mid-jump; at 3700 the skater stood on the ground nearer the camera. A HUD and a skater in the street
  mean the game is in a stage, past the talk text; whether the player was under control was not tested (no movement
  key was sent). These descriptions are from the first run's frames; the second run's frames were not looked at (only
  their probe lines, 100.0%, were).

What this does not show: the A presses that advanced the talk text are inferred from the recording's A changes and from
the HUD in the frames (the game was in a stage); whether the player was under control was not tested, and no frame was
captured during the talk.

## What each automated test covers (and nothing more)

- `keyboard_pad_state follows the key map of M4a-D5 (White/Black on the Shift keys, plan ruling R1)` and
  `gamepad_pad_state follows the pad map of M4a-D5`: every key and every gamepad button/axis of the map, as pure
  functions.
- `xplat input: the keyboard drives port 0 through pushed key events`: real SDL key events pushed on a hidden window
  for **Enter, Z and W** reach port 0's snapshot.
- `xplat input: a virtual SDL gamepad takes a port, reaches the snapshot, rumbles and leaves`: a virtual SDL gamepad.
- `LiveInput reads the keyboard through xplat`: only **Enter -> START** (down, then up) through `LiveInput::state`; it
  skips when a gamepad is attached, because the keyboard then has no port.
- `integration_input`: the script's START presses and A presses, played through `ScriptInput`, bring the game to the
  stage marker (g_park open, then the Partition5 reads of `mssn0101.bin` and `Stg00_.bin`) on 5 fresh runs; the marker
  completes before the script's A presses start to matter, and the test checks nothing the A presses do. It also checks
  that a recording of the script run (with a second controller unplugged at poll 2000: the log says
  `input: port 1 disconnected` and the recording holds the `disconnect` line) equals the script's changes and replays
  to the same marker.

## Still to do by a person (steps)

Run with the window shown and look at it, with live input and a recording:

```powershell
$u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid()); & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --userdata $u --record "$env:TEMP\jsrf_m4a_hand.txt" --log "$env:TEMP\jsrf_m4a_hand.log"; "exit=$LASTEXITCODE"; Remove-Item -Recurse -Force $u; Select-String -Path "$env:TEMP\jsrf_m4a_hand.log" -Pattern 'input: |Stg00_|mssn0101|TRAP|CRASH'
```

Click the window so it has focus, then:

| Step | Input | To note |
|---|---|---|
| Logos | Enter | whether the logos skip |
| Title | Enter at PRESS START | the main menu opens (New Game / Load Game / VS Mode) |
| Main menu | Down, Up, Enter on New Game | the cursor moves; New Game starts |
| GG's Garage talk | Z, about 8 times | the player comes under control |
| Garage | W/A/S/D, I/J/K/L | the player moves; whether the camera turns |
| Back | Backspace | where BACK should go back, what happened |

With an Xbox-style gamepad: plug it in after the logos and note that it takes port 0 (the log shows
`input: port 0 disconnected` then `connected`) and drives the same menus. Then play the recording back
(`--input-script "$env:TEMP\jsrf_m4a_hand.txt"`, a fresh `--userdata`, `--run-for 90`) and note whether it follows the
same path; a recording of a live session connects every port it names from the start (README, Input), and the game may
diverge where it depends on load timing (risk M4a-R3). Delete both temp files afterwards.

If a key does nothing where the game should react, criterion 3 is not met for it: report it with the log lines.

| Result | |
|---|---|
| Enter (START) and Z (A) from the logos into the GG's Garage | verified by injected key presses (above) |
| Arrow keys, W/A/S/D, I/J/K/L, Backspace, Shift, Q/E, X/C/V in the game | not run |
| Gamepad (hot-plug, menus) | not run |
| Replay of a live recording | not run |
| A person watching the window | not done |
