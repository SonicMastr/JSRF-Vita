# M4a: Input — Design

- **Date:** 2026-10-05
- **Status:** Implemented. Criterion 3: the keyboard path from the logos into the GG's Garage is verified with injected key presses (`scripts/live_keys_check.ps1`); a human visual and gamepad check is pending (`docs/superpowers/notes/2026-10-05-m4a-hand-check.md`). Plan: `docs/superpowers/plans/2026-10-05-m4a-input.md`.
- **Parent spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (umbrella), milestone M4 "Input, saves, replay" (§11). M4 is split in two (M4-D1):
  - **M4a** (this spec): real input reaches the game, so the menus can be navigated and a stage entered, live or from a script;
  - **M4b** (a later spec): lockstep replay (deterministic guest allocation, virtual time, deterministic async I/O, per-tick state hashes) and the save round trip.
- **Starting point:** M3b is merged (PR #4, merge commit `2490637`). The game runs to its title and renders it; all XPP input functions are M2 stubs that report no controller, so the title cycles its attract demo forever.
- **Evidence:** the M4 survey `docs/superpowers/notes/2026-10-05-m4-survey.md` ("survey §n" below): Ghidra (read-only) plus runtime census runs with a temporary emulated pad.

---

## 1. Goal and exit criteria

**Goal:** the game sees Xbox gamepads. On the host they come from SDL gamepads and the keyboard; for tests and repeatable runs they come from an input script. Input can be recorded to a script and played back.

**Exit criteria** (all must hold):
1. **A stage is entered from a script.** `jsrf.exe --hidden-window --input-script tests/integration/inputs/new_game.txt` with a fresh `--userdata` enters the GG's Garage (survey §2) on 5 consecutive runs: after the `NtCreateFile "\??\D:\Media\Z_ADX\BGM\g_park.adx"` line the log has the cache-partition reads `NtReadFile "\Device\Harddisk0\Partition5\Media\Mission\mssn0101.bin"` and then `NtReadFile "\Device\Harddisk0\Partition5\Media\Stage\Stg00_.bin"` (the plain opens of `\Media\Stage\Stg00_*` and `\Media\Mission\mssn0101.*` also happen at about 4-5 s of every boot, from the `D:` to `Z:` cache copy, so they prove nothing; a boot with an empty script has none of these reads; survey §2 correction), with no `TRAP` and no `CRASH`. The M3a/M3b pacing checks hold in those runs.
2. **Recording is faithful.** Running with `--input-script S --record R` writes a recording `R` whose polls are exactly the polls `S` produced (same poll index, port and state for every change). Replaying `R` as an input script reaches the same stage. (Input-level determinism only; lockstep game state is M4b.)
3. **Live input.** With no script, SDL gamepads and the keyboard drive the game. Unit tests push SDL events (gamepad buttons and axes through SDL's virtual joystick API, keyboard keys through `SDL_PushEvent`) and check the `XINPUT_STATE` the game would read. A hand check navigates the menus with the keyboard and is recorded in words in the notes.
4. **Unit tests** cover every XPP replacement (Xbox-layout structures with `static_assert`s), the pad mapping, the script parser and writer, and hot-plug deltas.
5. **Builds and docs.** All presets warning-free, all tests pass; `README.md` documents the input options, the key map and the script format.

**Out of scope (M4b and later):** lockstep replay and state hashing; virtual time; deterministic allocation; save-game round trip; memory units (the game reports no MU); rumble output beyond storing the value (forwarded to SDL when a gamepad supports it).

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M4-D1 | **Split M4 into M4a (input) and M4b (lockstep replay and saves).** | The survey shows input alone reaches a stage with no new traps, while lockstep needs deterministic allocation, virtual time and deterministic async I/O (survey §4) — a separate body of work. Same pattern as M3a/M3b. |
| M4a-D2 | **XPP input replacements live in `libs/xapi`** (`input.cpp`), registered like the M2 stubs: XInitDevices, XGetDevices, XGetDeviceChanges, XInputOpen, XInputClose, XInputGetCapabilities, XInputPoll, XInputGetState, XInputSetState. XMountMUA keeps failing (no MU) and XUnmountMU gets a no-op replacement. | Umbrella §7.3 (amended by M2-D1): XPP is replaced, the rest of XAPI runs natively. Survey §1.1 lists the exact set the game calls. |
| M4a-D3 | **One input source per run, chosen by the host**: live (default; SDL gamepads + keyboard), or a script (`--input-script`). `--record` writes whatever the source produced. The source is behind a small interface (`xapi::InputSource`) so the XPP functions never know where input comes from. | Tests and repeatable runs need scripts; the game must not see a difference. |
| M4a-D4 | **Scripts are keyed by the per-port XInputGetState poll index.** | The survey measured exactly one XInputGetState per game tick (poll index = tick + 3) on every run, with no game-memory knowledge needed. M4b, which needs lockstep, may re-key on the game's tick (survey §7 q4–q5). |
| M4a-D5 | **Pad mapping** (umbrella §7.3): SDL gamepad A/B/X/Y → the analog bytes A/B/X/Y (0 or 255); right/left shoulder → Black/White (255); triggers → analog LT/RT (0–255); START/BACK, sticks and stick clicks, D-pad map directly; thumbs to −32768…32767 with Y up positive (Xbox convention). Keyboard fallback on port 0: arrows = D-pad, Enter = START, Backspace = BACK, Z/X/C/V = A/B/X/Y, Left Shift/Right Shift = White/Black (amended by the M4a plan, ruling R1: A and S are the left stick's left and down), Q/E = LT/RT, WASD = left stick, IJKL = right stick. | Umbrella §7.3; one fixed, documented map. |
| M4a-D6 | **Ports:** SDL gamepads take ports 0–3 in connection order; the keyboard is port 0 when no gamepad occupies it. Hot-plug becomes `XGetDeviceChanges` insertion/removal deltas. | The game polls ports from the XGetDevices mask and re-creates its input layer on a change (survey §1.2). |
| M4a-D7 | **Thread model:** SDL events are pumped on the main thread (M3a); xplat keeps a mutex-protected per-port snapshot that the guest's XInputGetState reads on the game thread. | SDL input is main-thread; the game polls on its own thread (survey §5). |
| M4a-D8 | **Rumble:** XInputSetState stores the feedback, completes it (Header.dwStatus = 0, signal hEvent if given) and forwards motor speeds to `SDL_RumbleGamepad` when the port is a gamepad. | XDK semantics, survey §1.1; the game never waits on it in the census. |

## 3. Facts (survey summary)

- **Imports and conventions** (survey §1.1): XInitDevices 0x1BD5FA (RET 8), XGetDevices 0x1BD5FF (RET 4), XGetDeviceChanges 0x1BD621 (RET 0xC), XInputOpen 0x1C3BA1 (RET 0x10), XInputClose 0x1C3C16 (RET 4), XInputGetCapabilities 0x1C3C22 (RET 8), XInputGetState 0x1C3E14 (RET 8), XInputSetState 0x1C3E85 (RET 8), XInputPoll 0x1C3EBD (RET 4), XMountMUA 0x1BE7DE (RET 0xC), XUnmountMU 0x1BE8ED (RET 8: the `RET 8` is at 0x001BE9D6). XInputClose, XInputGetCapabilities, XInputSetState, XInputPoll and XUnmountMU are `unknown` in `xdk.csv` and get `stdcall` set in Ghidra and a re-export.
- **Device types:** `XDEVICE_TYPE_GAMEPAD` = table 0x1BC860, `XDEVICE_TYPE_MEMORY_UNIT` = 0x1BC7E0; the game uses no other type.
- **Game side** (survey §1.2–§1.3): a game-linked DirectInput8-on-XInput shim; one XGetDeviceChanges, XGetDevices, XInputPoll and XInputGetState per tick on the game main thread; capabilities read once at open (SubType, wButtons bits, analog-byte and thumb capability values); `dwPacketNumber` never read; pad table at 0x251DE0 (START = 0x1, A = 0x4 verified).
- **Flow** (survey §2): title state 3 accepts START only; START opens New Game / Load Game / VS Mode; START again → New Game → GG's Garage within ~1.2 s (the g_park BGM open, then the cache-partition reads of `Media\Mission\mssn0101.bin` and `Media\Stage\Stg00_.bin`, the marker of criterion 1); A advances talk text. The census script "START every 100 polls from 1500 to 2799, then A every 60 from 2900" reached garage gameplay; no TRAP or CRASH in ~200 s.
- **Saves** (survey §3): native XAPI over xkrnl; the game probes `U:\…\SaveMeta.xbx` and proceeds without a save. Nothing is needed for New Game.

## 4. Architecture

### 4.1 Libraries

```
host → xapi (input.cpp) → xplat (input) ; xapi::InputSource implemented by host (live, script, record)
```

- **`libs/xplat`** gains an input section: initialise SDL's gamepad subsystem with the window; the existing event pump (`xplat_pump_events`) also reads gamepads and keys; per-port snapshots in Xbox gamepad terms (`xplat_pad_state`: 16-bit digital buttons, 8 analog bytes, 4 thumbs) behind a mutex; connected-port mask and a change counter per port (`xplat_input_port_generation`, plan ruling R2); rumble passthrough. The keyboard map (M4a-D5) lives here. SDL headers stay inside xplat.
- **`libs/xapi`**: `input.cpp` with the nine replacements and the Xbox structures (`XINPUT_GAMEPAD`, `XINPUT_STATE`, `XINPUT_CAPABILITIES`, `XINPUT_FEEDBACK`, `XDEVICE_PREALLOC_TYPE` as used) with `static_assert`s (`xapi/xinput_types.h`); a device-handle table (4 ports); `xapi::InputSource` (interface: `connected_mask()`, `port_generation(port)` (plan ruling R2), `state(port, poll_index)`, `rumble(port, left, right)`), set by the host through `xapi::set_input_source`.
- **Host**: `host/input/` with `LiveInput` (xplat snapshots), `ScriptInput` (parsed script), `RecordingInput` (wraps another source and writes every change). CLI options `--input-script <file>`, `--record <file>`.

### 4.2 Script format

Plain text, one change per line, comments with `#`:

```
# poll port buttons [lt rt lx ly rx ry]
1500 0 START
1510 0 -
2900 0 A
2910 0 -
3000 0 - 0 0 0 32767 0 0
```

- `poll`: the per-port XInputGetState index (0-based) at which the state starts to apply; the state holds until the next line for that port.
- `buttons`: `-` for none, or `+`-joined names from `UP DOWN LEFT RIGHT START BACK LTHUMB RTHUMB A B X Y BLACK WHITE LT RT` (A…RT set the analog byte to 255 when no explicit trigger value follows).
- Optional analog fields: `lt rt` (0–255) and `lx ly rx ry` (−32768…32767).
- Every port named in the script is connected from the start of the run, neutral until its first line; `<poll> N disconnect` (poll ≥ 1) unplugs it before that poll, and no line for that port may follow (plan ruling R3: a port is polled only once connected, so its first line cannot be what connects it).
- The recorder writes the same format, one line per state change, so a recording is a valid script.
- Parsing rules (plan ruling R3): fields are separated by spaces or tabs; `#` starts a comment anywhere on a line; a line has 0, 2 or 6 analog fields; explicit `lt`/`rt` override the `LT`/`RT` names; names are upper case and appear at most once; each port's polls strictly increase. Errors name the line: `line <n>: <reason>`.
- Recording (plan ruling R4): the recorder writes each port's first poll even when neutral, then each change, then a disconnect at the poll after the last one served; a device swap on a connected port is not recorded. Two scripts have the same effect when their changes are equal after adding a neutral line at poll 0 for each named port and dropping lines that repeat the port's previous state (`host::input::normalized_changes`).

### 4.3 XPP semantics

- `XGetDevices(gamepad)`: the source's connected mask (bit n = port n). `XGetDevices(MU)`: 0.
- `XGetDeviceChanges(type, &ins, &rem)`: the bits that appeared/disappeared since the last report for that type; TRUE when either is nonzero. A port whose `port_generation` changed while it stayed connected counts as both removed and inserted, and `XGetDevices` makes its result the new baseline, as XAPI does (0x001BD621, 0x001BD5FF; plan ruling R2). `XInitDevices` takes the pads the source already has as that baseline: they are treated as already enumerated and absorbed. On hardware they would surface later, through the change bit that a USB arrival sets (0x001BD5D8), and the next `EnumDevices` would report them; here that report would be fatal. The DirectInput shim's `EnumDevices` fails on a change (0x001669D7), the game's input init stops at the failed call at 0x0005F40B before creating the 2D device in global 0x00251D74, and the first Progress.dat load crashes on that null (0x00048226; found by the Task 4 smoke boot). Controllers that arrive after `XInitDevices` are still changes.
- `XInputOpen(gamepad, port, slot, prealloc)`: a handle (pool memory, below 2 GB) for a connected port; NULL and `ERROR_DEVICE_NOT_CONNECTED` (via SetLastError semantics as the XDK does) otherwise. A device type other than gamepad, or a port of 4 or more, fails with `ERROR_INVALID_PARAMETER` (87; 0x001C3C09 for an unknown type; plan ruling R5). `XInputClose` frees the handle; a handle XInputOpen did not return is ignored with a warning.
- `XInputGetCapabilities`: SubType 1 (gamepad); all 16 wButtons bits, analog bytes 0xFF, thumbs 0xFFFF; rumble 0xFFFF/0xFFFF.
- `XInputPoll`: returns 0 (no-op; the source is polled by XInputGetState), or `ERROR_DEVICE_NOT_CONNECTED` for a removed port, as the original does (0x001C3EBD).
- `XInputGetState(h, s)`: fills `XINPUT_STATE` from the source at this port's poll index, increments the index; `dwPacketNumber` increments when the state changed; returns 0, or `ERROR_DEVICE_NOT_CONNECTED` for a removed port. A removed port's call copies the last state reported and does not advance the index (plan ruling R5). A handle XInputOpen did not return gets ERROR_INVALID_PARAMETER and a warning (once per function and handle) in every input function that returns a status; `XInputClose`, which returns none, ignores it with the same warning.
- `XInputSetState`: M4a-D8; returns 0. The motor speeds go to the source; live input keeps the last value per port in xplat and rumbles the gamepad from the main thread (plan ruling R7).
- `XUnmountMU`: returns `ERROR_INVALID_DRIVE` (15), the original's result for a unit that is not mounted (0x001BE912); `XMountMUA` never mounts one (plan ruling R6).

## 5. Verification

- **Unit tests** (`tests/xapi`, `tests/xplat`, `tests/host`): structure layouts; each replacement's results and errors; deltas over connect/disconnect; script parse (every token, errors with line numbers), round trip parse→write→parse; recorder output equals script semantics; xplat mapping via SDL virtual gamepads and pushed keyboard events.
- **Integration test** (`tests/integration`): 5 fresh-`--userdata` runs with `new_game.txt` (committed; it contains only button timings), `--hidden-window --run-for 75`; checks the stage marker (the g_park BGM open, followed by the Partition5 first reads of mssn0101.bin and Stg00_.bin), no TRAP/CRASH, pacing lines in band; a record-then-replay pair checks criterion 2; the recorded script also unplugs a second controller at poll 2000 (the game's hot-plug path), and the recording must hold that `disconnect`.
- **Log lines:** `input: source live|script <file>`, `input: port N connected|disconnected`, `input: recording to <file>`.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| M4a-R1 | The 0x13F80 pad-polling loop (`while game+0x24 … Sleep(16)`) polls without ticks, shifting poll indices against ticks (survey §1.3). | Never entered in the census. Scripts stay valid as long as the same input produces the same polls; M4b re-keys if needed. |
| M4a-R2 | SDL virtual gamepads for tests may behave differently from real devices. | Tests check the mapping layer through xplat's own snapshot, and the keyboard path through pushed events; one hand check covers a real device when available. |
| M4a-R3 | Timing-dependent title load (survey §4.3: RNG divergence in 2 of 4 run pairs) could make a fixed script miss a menu. | The census script reached the garage in every run; the integration test checks 5 runs; presses repeat every 100 polls, so a missed press is retried. |
| M4a-R4 | Texture format 0x7 is drawn magenta in the garage (M5). | Not an M4a criterion; logged. |

## 7. Execution order (for the plan)

1. Ghidra: set stdcall on XInputClose, XInputGetCapabilities, XInputSetState, XInputPoll, XUnmountMU; re-export; validate.
2. xplat input: SDL gamepad subsystem, snapshots, keyboard map, hot-plug, rumble; tests with virtual gamepads and pushed events.
3. xapi input structures and the nine replacements over `InputSource`; tests.
4. Host input sources (live, script parser/writer, recorder) and CLI options; tests.
5. Integration test (new_game.txt, record/replay pair) and docs (README input section, AGENTS layout, hand check).
