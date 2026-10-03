# M3a trap loop record

One row per iteration of plan Task 11 (spec M3a §5.3). "Evidence" is what Ghidra showed: the caller, the arguments
pushed, the callee convention, and which structure fields the guest reads.

| # | Trap line or symptom (before) | Function | Evidence | Change | Commit |
|---|---|---|---|---|---|
| 1 | No trap. Spec criterion 3 broken on a fresh `--userdata`: `frame 601` lines read 22 to 54 fps (10 s windows) for the first 46 s, with single game-thread stalls of 0.5 s, 3 to 5 s. Game QPC drift 0.00%, no `adxm_goto_mwidle_border`. | `xplat_vm_reserve(..., below_2gb = 1)` (`libs/xplat/src/win32/vm.cpp`, behind `MmAllocateContiguousMemory` and `NtAllocateVirtualMemory`) | Host cause, no Ghidra needed. Timing instrumentation (temporary, not committed): the game thread's own work between `Swap` calls was 2 to 11 ms in the copy phase, with file I/O only 20 to 60 ms per 300 frames; a sampling profiler over a 3 to 5 s stall showed the game thread in `ZwQueryVirtualMemory` for 26% of its samples and a loader thread at 100% CPU. A timer around the reserve showed 2407 below-2 GB reservations in 66 s, each walking 400 growing to 5829 `VirtualQuery` regions from the bottom of the address space (first-fit restarted at 0 every call): 17 s of walking in the first minute. The first-run cache copy (the game copies each `D:\Media` file to `Z:` on first use) makes thousands of small reservations, each taking a 64 KB granule. | Next-fit search: the next call starts where the previous reservation ended and wraps once. Test `xplat virtual memory: many small reservations below 2 GB stay fast` (3000 reservations: 12.6 s before, under 1 s after). Fresh-userdata runs after (the five runs of "Title path" below): every 10 s window reads 59.63 to 60.15 fps from frame 601 on (table in section 3), and `title.adx` opens at 41.7 s instead of 46 s. | 5840693 |

No trap and no `CRASH` was met: the boot Task 10 left behind already reached the title files without a missing kernel or XDK function. The one iteration above was a pacing defect (spec criterion 3), not a trap. `tests/golden/boot_frontier.txt` stays `RUN-FOR 20` (Task 12 replaces the test and the golden).

## Title path (plan Task 11 Step 3)

Five more runs, each with a fresh `--userdata` (deleted afterwards), `--hidden-window --run-for 65`, win-x86-debug, build at commit 5840693. Every run ended `run-for elapsed`, exit 0, with no TRAP or CRASH. The only WARN in every run is the known `NtSuspendThread: cannot suspend a running thread` (spec M2 §4.3).

**1. Order of the `\Media\Title\` opens** (identical in all five runs; risk M3a-R2 confirmed: the logo file comes first, then the title file). Each open is `NtCreateFile "\??\D:\Media\Title\<name>"`, and the first read of each file follows it by 1 to 4 ms:

| # | File | Run 1 | Run 2 | Run 3 | Run 4 | Run 5 |
|---|---|---|---|---|---|---|
| 1 | `LogoE.dat` | 1220 | 1264 | 1354 | 1260 | 1241 |
| 2 | **`TitleE.dat`** (the first `Title*.dat`) | **1237** | **1281** | **1369** | **1277** | **1256** |
| 3 | `TitleE.bin` | 1244 | 1286 | 1373 | 1282 | 1260 |
| 4 | `playdemo00.dat` | 1245 | 1287 | 1375 | 1283 | 1262 |

**2. Time of the first `Title*.dat` open**, in ms since the log started: 1237, 1281, 1369, 1277, 1256. The longest is 1369 ms. The boot reaches it about 1.4 s after the process starts, so `--run-for` needs only a few seconds to see it; the game then keeps running (see below).

What the game does afterwards, the same in all five runs (log times of run 1; the others are within 0.2 s):

* 1 s to 22 s: the first-run cache copy. About 150 file operations per second: each file the game wants is opened on `Z:` (not found, `0xC0000034`), opened on `D:`, read whole, written to `Z:\...~`, renamed, then read back from `Z:`. This is the game's own caching of `D:\Media` onto the cache partition (the log says `\Device\Harddisk0\Partition5`); it happens on the game thread, between frames.
* 22 s to 41.5 s: no file I/O at all, frames at 59.94 Hz.
* 41.56 s to 41.65 s: the attract-demo preload: `Player\SSizeCom.bin`, `Corn`, `Beat`, `Gum`, `Yoyo` models and `Sounds\SE\pv_*.dat` from `Z:`, then `Disp\SprNorm1.*` from `D:`.
* 41.7 s: `\Device\CdRom0\Media\Z_ADX\BGM\title.adx` opens (the first read is on the CRI thread). Last file activity of the run is at 42 s.

**3. Pacing lines after the title open** (all frame lines of each run, `frame <n>: <fps> fps, game QPC drift <x>%`; the drift is 0.00% in all of them):

| Window ends at frame | Run 1 | Run 2 | Run 3 | Run 4 | Run 5 |
|---|---|---|---|---|---|
| 601 (about 11 s) | 60.10 | 60.10 | 60.15 | 60.11 | 60.04 |
| 1201 (about 21 s) | 59.94 | 59.94 | 59.95 | 59.94 | 59.94 |
| 1801 (about 31 s) | 59.94 | 59.94 | 59.94 | 59.94 | 59.95 |
| 2401 (about 41 s) | 59.94 | 59.94 | 59.94 | 59.94 | 59.94 |
| 3001 (about 51 s) | 59.64 | 59.64 | 59.64 | 59.64 | 59.63 |
| 3601 (about 61 s) | 59.95 | 59.94 | 59.95 | 59.94 | 59.95 |

Every 10 s window is within 0.6% of 59.94 Hz (criterion 3 is 5%). The 3001 window (41 s to 51 s) is the one that contains the attract-demo preload at 41.5 s; it reads 59.63 to 59.64 in every run, which is about 50 ms (three fields) lost in the window. The 601 window reads 60.04 to 60.15, slightly above 59.94: the line is measured from the first presented frame, and the cause of the small excess in that first window was not investigated.

## Unexplained vblank lateness before 5840693

Before commit 5840693, in three of the first runs launched through the PowerShell tool, `Swap`'s wait for the next vblank overshot by 10 ms or more in about half the calls, for whole minutes (30 to 45 fps), including windows where the game did only 0.4 ms of work per frame and did no file I/O. The precise-timer request (`xplat_request_precise_timers`) was confirmed applied each time. The machine was at about 48% total CPU from other processes (32 logical CPUs) during those runs. No host cause was found; machine load and scheduling are the suspects. After the fix, about 15 runs on the same binary and launch method showed overshoot under 5 ms, and the five runs above and the Task 12 integration runs have every window within 0.6% of 59.94 Hz. If a future session sees flaky 10 s pacing windows, look at timer lateness first (log the actual minus requested wait in `VblankSource::wait_for_next_field`, `libs/xd3d8/src/vblank.cpp`, as a per-window histogram) before suspecting the game or the frame queue.

## A real window (spec M3a criterion 4, plan Task 13 Step 1)

Run by hand on 2026-10-03, win-x86-debug, a fresh `--userdata`, no `--hidden-window`, `--run-for 25` to 40, Windows 11 with Direct3D 12 (`rhi: SDL GPU device direct3d12`). The window opened at 640x480 client size, its title read `JSRF - frame <n>` and advanced by 60 every second (frame 300, 360, ... 1980 across the run), and the process ended by `run-for elapsed`, exit code 0, with no TRAP or CRASH.

What the window showed, sampled about every 0.7 s from the screen (the window brought to the front, the middle pixel read back) and compared with the clear colour the game passed to `D3DDevice_Clear` (a temporary, uncommitted log line in `libs/xd3d8/src/present.cpp`, reverted):

| Game frames | Last back-buffer clear of the frame | Window's centre pixel |
|---|---|---|
| 0 to 370 | `0xFF000000` (black) | 0, 0, 0 |
| 371 to 733 | `0xFFFFFFFF` (white) | 255, 255, 255 |
| 734 to 1096 | `0xFF000000` (black) | 0, 0, 0 |
| 1097 to 1459 | `0x00231F20` | 35, 31, 32 |
| 1460 on | `0xFF000000` (black) | 0, 0, 0 |

So the window shows exactly the game's clear colour, not a fixed black: it fades from black through white (the logo screens) and back, then dark grey, then black at the title. The frames 0 to 370 and 1460 on are black because the game clears to black there, not because nothing is presented. Two clears reach the back buffer each frame (`flags 0xF3, colour 0` and then `flags 0xF0, the colour above`); the later one wins, as on the Xbox. The window title shows the frame count.

`docs/superpowers/notes/2026-10-02-m3a-window.png` is the capture of the white stage (title `JSRF - frame 600`), cropped to the title bar and the client area: a solid white 638x504 image under a dark title bar with the window title, close, maximise and minimise buttons. It shows no game data, only the clear colour the game computes, so it is safe to commit (AGENTS.md rule 3).
