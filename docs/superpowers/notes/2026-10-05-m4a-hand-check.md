# M4a hand check (spec M4a §1 criterion 3)

**Status: the live keyboard check is NOT done.** The session that wrote this note (an automated implementer) had no
view of the desktop and no way to focus the game window or press keys in it, and the plan names no way to drive keys
programmatically. So nothing below was observed on screen. This note records what was verified by other means and
what still has to be done by a person, in the style of the M3b hand-check note: no claim is made for a step that was
not run. **No image of the game is committed** (AGENTS rule 3); what the window shows is described in words only.

## What is verified without the desktop

At commit `2c04830` (`win-x86-debug`, Windows 11):

- **Keyboard and gamepad map, in xplat.** `keyboard_pad_state follows the key map of M4a-D5 (White/Black on the Shift
  keys, plan ruling R1)`, `gamepad_pad_state follows the pad map of M4a-D5`, `xplat input: the keyboard drives port 0
  through pushed key events` (real SDL key events pushed on a hidden window) and `xplat input: a virtual SDL gamepad
  takes a port, reaches the snapshot, rumbles and leaves` all pass.
- **Live source.** `LiveInput reads the keyboard through xplat` passes: the host's `xapi::InputSource` returns the
  START/A/BACK/D-pad/stick/trigger values the map names.
- **The game's reaction to the buttons.** `integration_input` plays `tests/integration/inputs/new_game.txt` (START
  presses, then A presses, nothing else) through the same `XInputGetState` path the keyboard feeds, and the game
  leaves the logos, opens the main menu, picks New Game and loads the GG's Garage on every fresh run (the g_park BGM
  opens and the cache-partition reads of `mssn0101.bin` and `Stg00_.bin` follow; run 0: 42173, 43324 and 43792 ms).
  So START (menu and New Game) and A (talk text) do what the survey says.
- **Recording.** The same test records a live-format recording of the script run (`--record`) and its changes equal
  the script's; replaying it reaches the same stage.

## What was not checked, and has to be (steps for a person)

Run with the window shown, live input, recording what you do:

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
| Keyboard steps above | not run |
| Gamepad | not run (no view of the desktop; whether a pad is attached is unknown) |
| Replay of a live recording | not run |
