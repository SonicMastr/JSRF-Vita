# JSRF Decompilation

A native Windows port of *Jet Set Radio Future* (Xbox, NTSC-U), built incrementally:

1. A 32-bit Windows host (`jsrf.exe`) loads the original `default.xbe` at its original addresses and runs the original x86 code natively.
2. Xbox kernel and XDK library calls are redirected to our own reimplementations.
3. Game functions are replaced, one at a time, with readable C++ that is verified against the original.

**Status: milestone M2 in progress.** The host loads and patches the XBE, runs the original startup code (native XAPI on our own Xbox kernel) and stops at the first call that isn't implemented yet. M2 ends when that call is `Direct3D_CreateDevice`, and the run has reached that point. Nothing is playable yet. The roadmap is in the [architecture spec](docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md) (§11, milestones) and the [M2 spec](docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md).

You need your own copy of the game. No game data is included in, or ever committed to, this repository.

## Requirements

- Windows 10/11, 64-bit. The host itself is a 32-bit program.
- One of:
  - **Visual Studio 2022** with the *Desktop development with C++* workload (includes MSVC, MASM and CMake);
  - **Visual Studio 2026 Build Tools** with the C++ build tools.
- **CMake 3.28+** and **Ninja**. Both come with Visual Studio; standalone installs work too.
- **Python 3**. It runs `tools/validate_symbols.py` as part of the tests.
- **Git**. The repo uses submodules (doctest and SDL3), so clone with `--recurse-submodules`, or run `git submodule update --init` after cloning.
- *Only to re-export symbols:* Ghidra 12 with the GhidraMCP plugin. Normal building doesn't need it, because the exported symbols are committed in `symbols/`.

## Getting the game files

The host needs the game's extracted disc contents: `default.xbe`, with the `Media` folder next to it. Extract them from your own disc image with any Xbox ISO extraction tool (for example `extract-xiso`). You end up with:

```
<somewhere>\JSRF\
  default.xbe
  Media\
```

The supported version is the NTSC-U release: certificate title ID `0x5345000A`, version 1. `jsrf.exe` refuses any other XBE.

## Building

```powershell
git clone --recurse-submodules https://github.com/SonicMastr/jsrf-decompilation.git
cd jsrf-decompilation
.\scripts\build.ps1 -Preset win-x86-debug
```

`scripts/build.ps1` enters the Visual Studio developer environment for the right architecture, then configures, builds and runs the tests. Options:

| Option | Meaning |
|---|---|
| `-Preset <name>` | Which preset to use (see below). Default `win-x86-debug`. |
| `-NoTest` | Build only; don't run the tests. |
| `-Xbe <path to default.xbe>` | Also run the tests that need the real game (XBE parser facts, boot-to-first-trap, refusal test). Without it they skip. |

| Preset | Builds |
|---|---|
| `win-x86-debug` | the host (`jsrf.exe`), the libraries and all tests |
| `win-x86-release` | the same, optimized (RelWithDebInfo) |
| `win-x64-debug` | the platform-agnostic libraries and their tests only (the host is 32-bit) |

Build output goes to `build/<preset>/`. The host is `build\win-x86-debug\host\jsrf.exe`. The build copies the `symbols/` folder next to it.

Run each preset in a fresh PowerShell window or process. The developer environment accumulates within one session, so building two presets in a row in the same window can fail.

To work in an IDE (Visual Studio 2022 or CLion), open the repository folder directly; no `.sln` is needed. See [AGENTS.md → Opening in an IDE](AGENTS.md#opening-in-an-ide).

## Running

```powershell
.\build\win-x86-debug\host\jsrf.exe --xbe "D:\Games\JSRF\default.xbe"
```

| Option | Meaning | Default |
|---|---|---|
| `--xbe <path>` | The game's `default.xbe` (required) | none |
| `--data <dir>` | Folder holding the game's `Media` (maps to the Xbox `D:` drive). It must exist; the host refuses to start otherwise. | the XBE's folder |
| `--userdata <dir>` | Saves, cache and other writable data: `hdd\` (the hard disk's partition 1), `cache\<n>\` (cache partitions 3-5) and `partition0.bin`, the whole-disk image where the game keeps its cache-partition table. Delete the folder, or at least `partition0.bin`, to make the game set up (format) its cache partition again. | `userdata\` next to `jsrf.exe` |
| `--log <file>` | Log file. Lines are also printed to the console. | `jsrf.log` next to `jsrf.exe` |
| `--symbols <dir>` | Symbol tables exported from Ghidra | `symbols\` next to `jsrf.exe` |
| `--check-layout` | Only verify that the XBE address range is reserved correctly, then exit | none |

Exit codes:

| Code | Meaning |
|---|---|
| `0` | Ran to completion |
| `1` | Refused to start; the log says why (for example a wrong XBE, a `--data` folder that doesn't exist, or symbol data that doesn't match it) |
| `2` | Bad command line |
| `0x7A` (122) | Stopped at a trap: the game called something not implemented yet |

**What you'll see.** The log shows the XBE being identified, then a line counting what was patched. For example (the numbers move as M2 progresses):

    patched 24 fs: sites; XDK: 6 registered, 175 trapped, 66 native; kernel: 98 implemented, 22 trapped

- *registered*: XDK functions replaced by our code;
- *trapped*: functions that stop the game with a trap until they are implemented;
- *native*: original XAPI functions that run unmodified;
- *kernel ... implemented*: kernel functions and variables we provide.

The run ends with a `TRAP` line naming the first missing function and where the game called it from. The current one is in `tests/golden/boot_frontier.txt` (`Direct3D_CreateDevice`, the end of M2); the next implementation step (M3, the Direct3D library) starts from there. A few hardware-free D3D8 functions the game calls before it run unmodified on purpose; `symbols/gap_notes.md` lists them and why.

If the host crashes instead, the log contains a `CRASH` block with registers and a symbolized stack, and `jsrf-crash.dmp` is written next to the log.

## Tests

`build.ps1` runs them automatically (`ctest --preset <preset>`):

| Test | What it checks |
|---|---|
| `unit` | doctest unit tests for the libraries and host components |
| `validate_symbols` | The committed `symbols/*.csv` match their format and the verified binary facts |
| `layout_check` | `jsrf.exe` really owns VA `0x11000`–`0x288620` |
| `header_overwrite` | A process linked like `jsrf.exe` turns its own PE header page into the XBE/PE hybrid header (XBE header bytes plus `"MZ"`, `e_lfanew` and a copy of the NT headers) and checks that SEH, minidumps, TLS and module queries still work (spec M2-D3) |
| `integration` | Needs `-Xbe`. Boots the real XBE five times, each with a fresh `--userdata`, and checks that each run stops at the frontier trap in `tests/golden/boot_frontier.txt` with exactly one `TRAP` line, no `CRASH` and exit code 122, and that the `D:`, `T:`, `U:` and `Z:` links were created; it also checks that the host refuses a corrupted patch table, that it refuses a `--data` folder that doesn't exist (no game files needed) and that a crash on a guest thread reaches the crash filter (also no game files) |

## Repository layout

| Path | Contents |
|---|---|
| `host/` | The Windows hybrid host: XBE loader, patching, traps, fake Xbox kernel structures, boot |
| `libs/` | Platform-agnostic libraries: `xplat` (platform layer over SDL3), `xkrnl` (the Xbox kernel), `xapi` (XAPI replacements: stubs for input and memory units) |
| `tools/` | The Ghidra export script and the symbol validator |
| `symbols/` | Committed symbol exports from Ghidra, plus hand-written overrides and notes |
| `tests/` | Unit and integration tests |
| `docs/superpowers/` | Specs, plans and notes |

Contributors and AI agents should read [AGENTS.md](AGENTS.md) first. It has the project rules, Ghidra workflow and toolchain details.
