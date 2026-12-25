# M30: the device thread (design)

Date: 2026-12-23. Branch: `claude/wt-jet2-port`. Base: the Jet2 port (`jet2/port`, Jet2 837fa76).

The user's direction (2026-12-23): "Use those cores! Split as much as is possible to effectively use all available CPU
resource and parallelism to cut down on per-frame times", and "remember we have NEON, and we can move anything that can
be done on the GPU to the GPU. L1 is 64kb per core, 32 for data, 32 for instructions. And we have a shared 2MB L2 for
all cores." The target is 60 frames a second on four cores (CapUnlocker); three cores need only a working fallback.

Sources of the facts below: the call survey `jet2.out/opt/audit/d3d-call-survey.md` (outside the repository; its
findings that this design rests on are repeated here), the CPU capture note
`docs/superpowers/notes/2026-12-23-m29-cpu-capture-g1.md`, and the patched `host/device.cpp` that
`jet2/port/device/check_patches.py --out` writes (line numbers are of that file at port a28f4b6b).

## 1. Why

The game thread is the frame. Measured on the title flyover (device, GXM renderer, bank-m29b):

| What | ms a drawn frame |
|---|---|
| Game thread, all | 31 to 34 |
| of it: the game's update, two ticks | 8.6 to 10.1 |
| of it: the Direct3D draw calls (Jet2's device layer, our recorder, waits) | 16 to 19 |
| of it: the game's own draw traversal | about 6 |
| Core 1 (render thread) busy | 18% |
| Core 2 (verify worker and others) busy | 15% |
| Core 3 (mixer) busy | 25% |

Three cores idle while one does everything. Jet2's device layer is the largest single block on the game thread, and it
depends on the game only through the Direct3D calls and a small, known set of memory (section 3). It can run on its
own core.

Core 0's L1 is the second reason. A draw today runs the game's traversal, Jet2's `Prepare`, `DrawKept` and
`DrawPlaced`, the device hooks and our GXM recorder one after the other, 620 times a frame, through one 32 KB
instruction cache and one 32 KB data cache. With the split, core 0 keeps the game's code and data, and core 1 keeps the
device layer's.

## 2. What is built

```
core 0   game thread     update, the draw traversal; records each Direct3D call into the call ring
core 1   device thread   plays the call ring into Jet2's device layer (host/device.cpp), which hands each GXM draw on
any but 0 encode thread   decides each draw and records it into the GXM ring (2026-12-24, D25)
core 2   render thread   plays the GXM ring into libgxm (as today, moved from core 1); CRI's and the file threads; the
                         stage list job (2026-12-24, D26)
core 3   mixer, vblank, watchdog
```

Phase 1 (this spec's plan): the split itself, with the game thread waiting at `D3DDevice_Swap` until the device thread
has played the frame. A frame is then update + max(traversal, device layer) instead of update + traversal + device
layer. Phase 2 (planned from Phase 1's numbers, section 9): the device thread plays frame N while the game thread
updates frame N+1.

### D1. Three classes of entry

Every symbol the device layer (`host/device.cpp`, `host/textures.cpp`, `host/shaders.cpp`) defines and another object
file uses is in one table, `jet2/port/calls/entries.py`, with a class and a reason. There are 139 such symbols today
(`nm` over the build's objects). A build check (`check_entries.py`) fails when a symbol is used from outside and is
not in the table, so a new Jet2 version cannot add an unclassified one.

| Class | What the game's call does | Which |
|---|---|---|
| direct | runs Jet2's function as today, on the caller's thread | only an entry that is hot on the game thread or is called from other threads, and that touches no state the device thread uses. The stores into the game's own state arrays (the 29 `STATE_SETTER`s, `SetRenderState_Simple`, the four `SetTextureState_*`); `SetPixelShader` and `SetPixelShaderConstant` (D5); header arithmetic that only reads (`D3DSurface_GetDesc`, `D3DTexture_GetLevelDesc`, `D3DResource_GetType`); constants (`Direct3DCreate8`, the caps and mode queries, tiles, gamma, `D3DDevice_AddRef`, `D3DDevice_Release`, `GetRasterStatus`); the clock and entries other threads call (`BlockUntilVerticalBlank`, `SetVerticalBlankCallback`, `HostGameSeconds`, `HostTicks`, `HostFast`, `HostTraceOn`, `HostLogAddressSpace`); the game thread's own state (`HostFrameNumber`, `HostHudAway`); two that read only mod files (`HostTitleOnlineDrawn`, `HostModGraffiti`); and the settings entries of `host/window.cpp` that only store a value `Present` or `HostSkipDraw` reads on the game thread (`HostApplyDisplaySettings`, `HostRemakeTargets`, `HostSetTickRate`, `HostPendingTickRate`, `HostHdrPeak`, `HostHdrShown`), with `HostTextureMission` (an atomic flag) |
| recorded | copies its arguments into the call ring and returns; the device thread calls Jet2's function | the hot calls of a frame: `DrawVertices`, `DrawIndexedVertices`, `DrawVerticesUP`, `Begin`, `SetVertexData2f`, `SetVertexData4f`, `End`, `SetTransform`, `SetTexture`, `SetStreamSource`, `SetIndices`, `SetVertexShader`, `SetVertexShaderConstant`, `SetShaderConstantMode`, `SetLight`, `LightEnable`, `SetMaterial`, `SetViewport`, `Clear`, `HostBackdrop`, `HostEndScene`; `HostShrinkScene` since D24 |
| game | answered on the game thread from a copy the entry points keep | `GetTransform`: the matrices `SetTransform` was given, identity after the device's initial state. Jet2's device layer stores them unchanged, so the copy is the same value |
| waiting | waits until the device thread has played everything recorded, then runs Jet2's function on the game thread | everything else: creates, `D3DResource_AddRef`, `D3DResource_Release`, `Register`, contiguous memory, every lock, `GetSurfaceLevel` (direct since D24), `GetBackBuffer`, `GetDepthStencilSurface`, `GetTexture2`, `SetRenderTarget`, `CopyRects`, `Swap`, `Reset`, `CreateDevice`, shader create and delete, `DrawIndexedVerticesUP` (no caller), `HostHudBar`, `HostWindowBar`, `HostGraphicsShowing`; `HostSkipDraw` (once a tick, when the ring is empty in Phase 1: it moves the tick count); the three `XGSet...Header` (they write a header that an unplayed draw may name; load time); and the settings entries that reach the renderer or write what a draw reads (`HostSetVSync`, `HostMaxSamples`, `HostHdrChanged`, `HostHdrPeakChanged`) |

A waiting entry is for the game thread. One called from another thread is logged once as an error and runs as it
does today (the survey found none). Symbols that are not entries at all (data such as `g_burstRequested`, and the
C++ runtime's shared template code that happens to be emitted in a device-layer object) are listed as such.

The waiting class is what makes the design safe to build in steps: it is exact by construction (the device layer has
one user at a time), it needs no knowledge of a function's arguments, and any entry can be put in it. Phase 1 puts the
twenty hot calls in the recorded class and leaves the rest waiting. A wait in the middle of a frame costs little in
Phase 1: the game thread records faster than the device thread plays, so the device thread is busy from the frame's
first record to its last either way (the same total as one wait at `Swap`).

### D2. How the build puts our code between the game and the device layer

The game's objects call `D3DDevice_SetTransform`; `host/device.cpp` defines it. Both are `extern "C"`, so only the name
joins them.

- The three device-layer files are compiled with a generated header forced in (`-include`), which renames each
  recorded and waiting symbol: `#define D3DDevice_SetTransform jet2dev_D3DDevice_SetTransform`. Jet2's function is
  then `jet2dev_D3DDevice_SetTransform`, and so is every call of it from inside the device layer, which is right: the
  device layer calls itself on whichever thread holds it.
- Recorded entries: `jet2/port/calls/entry_points.cpp` defines the real names. Each copies its arguments into the call
  ring (D3). `jet2/port/calls/replay.cpp` calls Jet2's functions by their `jet2dev_` names; only Jet2's three files
  are compiled with the forced header.
- Waiting entries: a generated assembly file defines each real name as six instructions: save the argument registers
  (`r0`-`r3`, `d0`-`d7`), call `jet2_calls_enter_waiting`, restore, and branch to `jet2dev_<name>`. So a waiting
  entry needs no prototype, and Jet2's function returns straight to the game. The four with C++ names
  (`HostSetVSync`, `HostMaxSamples`, `HostHdrChanged`, `HostHdrPeakChanged`) are written out with their types
  instead, because their symbol names carry them.
- Direct entries are not renamed.

The header and the assembly file are generated from `entries.py` at build time; nothing of Jet2 is copied.

### D3. The call ring

The existing `jet2::gxm::Ring` (single producer, single consumer, variable-length records, tested under
ThreadSanitizer) carries the calls. One instance, 128 KB by default (`JET2_CALL_RING_KB`), producer the game thread,
consumer the device thread. A full ring makes the game thread wait. Records hold copies of everything the call's
pointers pointed at that can change before the replay: matrices, constants, lights, the material, the viewport, clear
rectangles, `UP` vertices. A record that would not fit (`UP` vertices over the ring's record limit) is not recorded:
the entry waits and calls directly.

The device thread sleeps on the ring's wake signal and spins briefly before sleeping, so a wait from the game thread
costs microseconds when the ring is nearly empty.

Cache: a title frame's records are estimated at 60 to 120 KB (620 draws, about 190 constant blocks, the state words);
the plan measures it. The ring is the only memory both threads touch per call. It stays inside the 2 MB L2; each
side's own words of the ring are on their own cache lines already.

### D4. The state arrays: the game's and the device's

The game writes `D3D__RenderState[146]` and `D3D__TextureState[4][32]` directly (102 write lines and 98 helper calls
in the game, survey Part C), and Jet2's device layer reads them at each draw. So they cannot be recorded as calls.

- The forced header renames both arrays, and `D3D__IndexData`, in the device-layer files. The device layer then reads
  its own arrays (`jet2dev_RenderState`, `jet2dev_TextureState`, `jet2dev_IndexData`, defined in `replay.cpp`).
- Before each recorded entry that can draw (the draws, `End`, `Clear`, `HostEndScene`) and before each waiting
  entry, the game thread compares the game's arrays with a shadow of what the device's arrays hold and records the
  words that differ. The replay stores them. Equal arrays record nothing.
- It compares only what was written since the last time (2026-12-24, in place of D17's whole compare, which read
  2.2 KB a draw: 1 ms of a frame in the Dogenzaka market). In the game's C++ code, and in the parts of `device.cpp`
  that write the game's arrays, the arrays' names mean classes that mark the line of eight words a write goes to and,
  when an address is taken, the whole array (`calls/state_marks.h`; the names are switched in the build's copy of
  `d3d8.h` by `build/patch_xdk.py`). Check mode also compares everything and reports a word without its mark.
- The functions that write the game's arrays for the game stay direct and keep writing the game's arrays: in
  `device.cpp` the region of the `STATE_SETTER`s and `SetTextureState_*`, the pixel shader region (D5) and
  `InitState` are compiled with the two arrays' renames switched off (`#pragma push_macro`, `#undef`,
  `#pragma pop_macro`). `InitState` runs inside a waiting entry; a call at its end stores the words that differ
  into the device's arrays at once.
- The device layer's own write, the temporary `FOGENABLE = 0` of the "no fog" option in `DrawPlaced`, lands in the
  device's array, which is where the draw reads it.

The game's arrays therefore hold exactly what Jet2's single array held at every moment, and the device's arrays hold
at each replayed draw what the game's held when that draw was called.

### D5. The game thread's halves

Three recorded or direct entries change something the game reads before the replay would get there.

| Entry | What the game needs at once | How |
|---|---|---|
| `SetIndices` | `D3D__IndexData`, which the game reads in its next statement | the entry point stores the index buffer's `Data` in the game's `D3D__IndexData`; the replay sets the device's copy and `s_baseVertex` |
| `SetTransform` | `g_viewVolume`, which Jet2 widens for the wide screen when the projection is set and the game's culling reads later in the frame | an anchored edit ends `D3DDevice_SetTransform` before that block and makes the block a function of its own, `jet2_SetTransform_game`, which the entry point calls on the game thread. It reads `s_wideScale`, which changes only inside waiting entries |
| `SetPixelShader`, `SetPixelShaderConstant` | the render state words 0 to 56 and the three after, which Jet2 copies from the shader's definition | both stay direct and run whole on the game thread, on the game's array and on a game-side copy of `s_pixelShader` (the same macro region as D4). One inserted line at the end of `SetPixelShader` records "the device's `s_pixelShader` is this definition" (`jet2dev_set_pixel_shader`); the words reach the device with the next draw's state words. `DeletePixelShader` (waiting) also clears the game-side copy |

`GetTexture2` waits in Phase 1.

### D6. What the device layer reads from the game during a draw

`nm` shows the whole list of game symbols the device-layer files use: `HostCurrentDrawAction`,
`HostDrawActionObject`, `HostPlayerState`, `HostStateHash`, `g_projectionBuffer`, `g_viewVolume`.

- `HostCurrentDrawAction` (the title's strips, `TitleDraw`) and `HostDrawActionObject` (the start of the HUD) are
  read in the middle of a draw and name the action being drawn, which is another one, or none, by the time of the
  replay. The game thread calls both before each recorded draw and each waiting entry, and records them when they
  differ from the last ones recorded (a context record: the action's id, its vtable, whether there is an object). The forced header renames both in the
  device-layer files to functions of `replay.cpp` that answer from the last context record played.
- `g_projectionBuffer` is used for its address only; `g_viewVolume` is written only by the game's half (D5).
- `HostPlayerState` and `HostStateHash` are called from `HostSkipDraw`, the crash report and `Present`: game thread.

The draw's caller (`__builtin_return_address(0)` in `DrawScope`, which the verifier's log names) is recorded with each
draw and handed to `DrawScope` at the replay.

### D7. Who holds the device layer

One thread at a time runs Jet2's device layer and the GXM recorder under it:

- the device thread, while the call ring holds records;
- the game thread, inside a waiting entry, after `Ring::drain()` has returned (the ring is empty and the device
  thread is back in its sleep, touching nothing but the ring).

The hand-over is ordered by the ring's atomics, so each side sees the other's writes. `D3DDevice_Swap` is a waiting
entry: `Present` runs whole on the game thread in Phase 1, with the pacing, the tick count, the event pump and the
settings exactly as today.

### D8. Memory the game rewrites

Dynamic geometry is locked, written and drawn many times a frame from the same buffer (quad batches, text, particles,
trails, lens flare, shadow volumes; survey Part E), and Jet2 reads vertex memory when the draw is played, not when it
is called.

- `D3DVertexBuffer_Lock` and the texture locks are waiting entries: the device thread has played every earlier draw
  before the game gets the pointer.
- The game's own announcements, `jet2_memory_written` (index data, wrapped buffers, the swizzle at `Unlock`) and
  `jet2_memory_releasing` (a free that can unmap), wait in the same way when called on the game thread while records
  are unplayed.
- Every free of the game's heap reaches `jet2_memory_releasing` (`host/crt.cpp`), many a frame, most of them of small
  blocks. Only a free of 64 KiB or more (`Verifier::UNMAPPABLE`, the size from which a block can be unmapped) waits.
  A smaller block stays mapped: a record that still names it reads the bytes it had, unless the game writes there
  again before the replay, which is the gap of the next paragraph.
- `UP` vertices and `Begin`/`End` values are copied into their records.

What is not covered is a write with no announcement at all between a draw's call and its replay. The survey found no
such producer. A check mode (D10) looks for one on the device.

### D9. Modes

`--device-thread <mode>` (`JET2_DEVICE_THREAD`):

- `inline`: no device thread. Recorded entries apply the state words and call Jet2's functions at once; waiting
  entries call them. This is the whole mechanism of D2, D4, D5 and D6 with no threading, and it must draw exactly
  what the build before it draws.
- `thread`: as designed above.
- `check`: `inline`, and it looks for D8's gap (D10).

The default is `inline` until the device checks of section 8 pass, and `thread` after. Without CapUnlocker (three
cores) `thread` falls back to `inline`, and the threads are placed as today.

### D10. The check mode

It answers one question exactly: would any draw have read other bytes if a device thread had played it later?

The draws run at once, as in `inline`, so the picture is the reference. Two inserted lines in Jet2's device layer
report what a draw that is not kept reads from the game's memory as it reads it: in `Fetch`, each stream's vertex
range; in `DrawIndices`, the indices. The check hashes each range and keeps (address, bytes, hash, the draw's caller)
in a list. At every point where `thread` mode waits for the device thread (a waiting entry, a memory announcement,
which includes `Swap`), before anything else runs, it hashes every listed range again and empties the list. A range
whose bytes changed is one a device thread could have read after the change: it is logged with the draw's caller,
once a caller, and counted; the frame line of D12 gives the count.

This is the latest a replay can run in Phase 1, so a run with no difference shows that no draw of that run depends on
when it is played. The check covers vertex and index bytes. Texture memory keeps Jet2's sampled check, which a replay
runs within the same frame. It is slow and never on by default.

### D11. Thread placement

With the fourth core:

| Core | Threads (priority) |
|---|---|
| 0 | game (96) |
| 1 | device (96) |
| 2 | display queue (64), ADX vsync (81, 82), ADX idle (85), stage list (92), render (96), ADX safe (103), file stream (112), file io (112) |
| 3 | vblank (70), mixer (72), watchdog (90) |
| 1, 2 or 3 | encode (128) |
| 2 or 3 | worker (140: the verify worker and the event thread) |

CRI's threads and the file threads were on core 3 until 2026-12-24. There is no time slicing, so they ran only when the
mixer slept, and in the market's crowd the mixer needed 94 to 141% of the core for seconds: the music's buffer holds
0.37 s. The renderer uses about 22% of core 2 there. With the mixer made too heavy on purpose, the first load then took
more than the game's 15 s for a read and the game stopped itself; with this table the same run loads and plays on.

Without it: the table of today (render on core 1, the rest on core 2), and `inline` mode.

The device thread's stack is 2 MiB, the main thread's size (`sceUserMainThreadStackSize`), on which Jet2's device
layer ran before. The renderer's two GPU-time waiters stay on core 2 and run at priority 95, one above the renderer:
equal priorities are not time-sliced, and a waiter that had to wait for the renderer would stamp the GPU's time late.

### D12. What the log says

Every two seconds, with the other frame lines: records and KB a frame, state words a frame, waiting calls a frame with
the entries called by name (the most frequent first, eight at most), the game thread's wait in them (ms a frame), the announcements that had to
wait and their time (a frame), the device thread's busy time (ms a frame: the time it had records to play, without
the looks at an empty ring), and the ring-full waits. These numbers
decide Phase 2's conversions.

## 3. Why the replay draws the same picture

The survey's hazards for a replay later in the same frame, and where each is settled:

| # | Hazard | Settled by |
|---|---|---|
| 1 | Renderer and device state touched from the game thread | D1: every such entry is waiting; D7 |
| 2 | A resource destroyed while a record still names it | `D3DResource_Release` and the shader deletes: waiting; a free that can unmap: D8 |
| 3 | The state arrays change between call and replay | D4 |
| 4 | Arguments that do not outlive the call | D3: copied |
| 5 | Vertex and index memory rewritten after its draw | D8; D10 looks for what it misses |
| 6 | `D3D__IndexData` read live by `DrawKept` and `Watch` | D4: the device's own copy |
| 7 | A generation read live stamps new bytes as old | D8: the announcement waits first, so no unplayed draw is left to read the generation it raises |
| 8 | The draw's action read from the game mid-draw | D6 |
| 9 | Values the game reads that the replay would set late | D5; `GetTransform` from the game thread's copy; `GetTexture2`, descriptions: waiting or direct |
| 10 | "No fog" writes the state array during a draw | D4 |
| 11 | Counts that are not atomic (`Common`, `g_textureEpoch`, `s_targetEpoch`) | one holder at a time (D7): every entry that touches them is waiting |

Frame order: `Swap` waits, so no draw of frame N is played after frame N's `Present` or during frame N+1's update.

## 4. Showing it on the device: the frame digest

Screenshots of four frames are not enough for a change of this size, and the title's content follows the game's ticks,
not the frame number, so two runs do not show the same thing in the same frame. Two additions make runs comparable:

- **Every tick drawn** (`JET2_EVERY_TICK=1`): `HostSkipDraw` never skips, as in Jet2's own fast test mode. The game
  runs slower than real time below 60 frames a second, and each tick is one frame.
- **The frame digest** (`JET2_DIGEST=<first tick>-<last tick>`): for each drawn frame in the window, one log line with
  the tick, the number of draws and a 64-bit hash of everything the device layer handed the renderer in that frame:
  each draw's states, samplers, viewport, scissor, blend factor, stencil reference, constants, sent vertices and
  indices, and for each shader, texture and kept geometry a content id made when it was created (the source's hash;
  the description and the texels; the vertices and indices), plus the clears and copies. No pointer goes into it.
- **Shots by tick** (`--shot-ticks`): the picture of the first frame at or after each listed tick.

Two runs with equal digest lines sent the renderer the same frames. The first device run is a control: the same build
twice. If the control differs (the game or the device layer is not a function of the tick count), the lines say at
which tick and in which frame, and the tool is narrowed before it is used as evidence.

## 5. Tests (PC, `jet2/port/tests/calls/run.sh`)

- The record formats: each recorded entry's record round-trips its arguments, including a `UP` draw's vertices and a
  constant block of 96 registers; an oversized `UP` draw takes the waiting path.
- The state words: no difference records nothing; a difference in any one word of either array is recorded and
  applied; the shadow follows; two writes that restore a word record nothing.
- Order: a script of calls played through `inline` and through `thread` (a real second thread, a small ring so that
  it fills) reaches a fake device layer in the same order with the same bytes. Run under ThreadSanitizer as well.
- The context record: recorded when the action changes, not otherwise.
- The check mode: a byte of a reported range changed before the next waiting entry is reported with the draw's
  caller, once; unchanged ranges are not; the list is empty after each such point.
- `entries.py`: every symbol has one class and a reason; the generated header and assembly name exactly the recorded
  and waiting symbols; `check_entries.py` fails on a symbol that is not in the table (a made-up `nm` listing).
- The anchored edits: `check_patches.py` applies them in its three orders, and text tests assert the regions (the
  macro regions' ends, the function boundary in `SetTransform`, the inserted line in `SetPixelShader`).
- The digest: equal input gives equal lines; a change in any hashed field changes the hash; pointers do not.

## 6. Options and log lines added

`--device-thread inline|thread|check`, `--shot-ticks a,b,c`, and the environment switches `JET2_EVERY_TICK`,
`JET2_DIGEST`, `JET2_CALL_RING_KB`. Log: `calls: mode ...` once at the start, the two-second line of D12, the
digest lines, and the check mode's lines.

## 7. What does not change

Jet2's clone and the ISO are not modified; nothing of Jet2 is copied into the repository (the edits are anchored
insertions of our own text, the tables hold names). The GXM renderer, the bank and the sound are untouched except for
the digest's hashing in `GxmDevice` and the render thread's core. The pacing, the tick rule and `Present` are
untouched in Phase 1.

## 8. Device checks, in order

1. Control: the build with the digest and no device thread yet, twice, `JET2_EVERY_TICK=1`, the same window of ticks
   in the flyover: equal digest lines.
2. The digest build before M30 against the M30 build in `inline` mode: equal digest lines, equal shots by tick.
3. `inline` against `thread`: equal digest lines, equal shots; no critical error; a clean exit.
4. `check` mode, title: 0 differences.
5. Timing at real pace (`JET2_EVERY_TICK` off), `thread` against `inline`, content matched by draws and indices of
   scene 0: the game thread's milliseconds a drawn frame, the frame rate, the D12 line; a Razor CPU capture with
   symbols (the thread table must show the device thread on core 1 and the render thread on core 2) and a GPU capture.
6. A stage (a mission, if Jet2's skip to a mission works on the port): load, play for a minute, exit; no critical
   error; the same stage in `check` mode: 0 differences.

Success for Phase 1: checks 1 to 4 and 6 pass, and check 5 shows the game thread at least 5 ms a drawn frame shorter
in the flyover.

## 9. Phase 2 (outline; planned after Phase 1's numbers)

The device thread plays frame N while the game thread updates frame N+1. A frame is then
max(update + traversal, device layer). What it needs, from the survey's second hazard table:

- `Present` split at a function boundary: the renderer's part is recorded; the pacing, the tick and frame counts, the
  event pump, the tests and the settings stay on the game thread; `s_menu` and `s_stage` travel with the frame.
- One frame in flight: `Swap` waits for the replay of the frame before.
- Dynamic geometry by copy: a draw from a buffer that was locked after its first use carries its vertex and index
  bytes in the record, so a lock no longer waits.
- The per-frame waiting entries that D12 shows on the flyover and in play (expected: `SetRenderTarget`, the vertex
  buffer lock, `Release`, `GetTransform`, the HUD bars) get game-thread halves and become recorded.
- Frees and unmaps during update wait for the replay.

After Phase 2 the stages are measured again and the slowest is split further (the device layer's own stages, load-time
texture work on the worker cores).

## 10. Risks

- A device-layer function that is direct and should not be. The class table carries a reason for each; the reviewer
  checks every direct entry against the patched source.
- The GXM recorder's producer side changes thread between the device thread and the game thread (waiting entries).
  The plan checks it for anything tied to a thread's identity.
- The verify worker reads kept geometry while the game runs, as today; nothing changes for it in Phase 1.
- The digest may not be stable between runs (check 1). Then pictures by tick are the evidence and the digest is
  narrowed to what is stable.

## 11. Phase 2, first part: the waits of a frame (2026-12-23)

Phase 1's numbers (`gxm-m30c`, title flyover, thread mode): 46.5 fps, a frame 21.2 ms = update 6.6 + draw 13.8 +
present 0.8; the device thread has records to play for 14.5 ms of it. A frame is update plus the replay, because
`Swap` waits for the replay. The waits a frame by name: `D3DVertexBuffer_Lock` 7.0 (up to 12 later in the run),
`D3DDevice_SetRenderTarget` and `HostSkipDraw` once a tick, `D3DDevice_Swap` 1.0, `HostWindowBar` 1.0.

The frame in flight of section 9 needs every one of them gone except `Swap`'s own: a wait in the middle of frame N+1
would wait for frame N's replay too. This part removes them and changes nothing else; `Present` still runs whole on
the game thread after `Swap`'s wait, so by itself it moves no time (the replay stays the long side of the draw
phase). The second part (section 12, to be written from this part's numbers) splits `Present`.

A new entry kind, `split`, joins D1's table: the game's name is a hand-written function in `entry_points.cpp` that
answers on the game thread and waits only in the cases its decision names. A split entry keeps its index in
`waiting_names.h`, so the log's counts still name it when it waits.

### D13. A vertex buffer the game writes again is dynamic: its draws carry their bytes

The game thread keeps a small table of vertex buffers by the address of their memory (the header's `Data`, so two
headers over the same memory are one buffer), with four facts each: `drawn` (a recorded draw named it as stream 0),
`dynamic`, `shared` (it was bound to a stream above 0 once), and the frame of its last lock. Only stream 0 is ever
copied, and a draw by reference reads every stream when it is played, so a shared buffer is never dynamic: its
locks wait as today.

- `D3DVertexBuffer_Lock` of a buffer that is not dynamic waits as before and runs Jet2's function. If the buffer was
  drawn and is not shared, it is dynamic from then on.
- The lock of a buffer that `CreateVertexBuffer` made (its memory is its own), that no recorded draw has named and that
  is not shared does not wait either, and is recorded like a dynamic one's: no record that is still to be played reads
  that memory. Added 2026-12-24: during a boost an effect locked a buffer every frame and then drew no vertices from it,
  so it never counted as drawn and waited up to 3 ms a frame.
- `D3DVertexBuffer_Lock` of a dynamic buffer does not wait. The pointer is the header's `Data` plus the offset, which
  is all Jet2's function answers. The call is recorded and replayed (its answer thrown away), so the device layer's
  generation of that memory moves in call order as it does today.
- A recorded `DrawVertices` or `DrawIndexedVertices` whose stream 0 is a dynamic buffer, with a vertex layout that
  reads stream 0 only, is recorded as the `UP` draw of the same vertices: `DrawVerticesUP` of
  `[first, first + count) * stride`, or a new record, the indexed `UP` draw, that holds the indices less their lowest
  and the vertices from `base + lowest` to `base + highest`. Jet2's `UP` path fetches the same floats and expands and
  submits the same way (`Fetch`, `Expand`, `Submit`); it leaves out the cache (`DrawKept`, `Watch`), which never keeps
  a buffer whose bytes keep changing.
- A dynamic draw that cannot be copied (another stream in the layout, no stride, or more bytes than a record holds)
  waits for the device thread and is made by reference on the game thread, as a record too large for the ring is
  today.
- A dynamic buffer that has not been locked for 120 frames is no longer dynamic: its next draw goes by reference
  again (and may be kept), and its next lock waits once. So a mesh rewritten once does not pay copies for the rest
  of the run.
- The layout's streams come from the game thread's own copy of the vertex shader handle and a function added to
  Jet2's file, `jet2dev_single_stream(handle)`, which only reads (the handle table under its lock, or the FVF bits).
- The table forgets a buffer when its last reference is released (the waiting case of D14's `Release`), so a new
  buffer at the same address starts with no facts.
- Inline mode keeps no table: a lock and a draw are Jet2's functions as before.

Index memory keeps D8's rule: the game's announcements wait. The D12 line counts them; if a frame shows any after
this part, index buffers get the same treatment.

### D14. Reference counts are the game thread's; SetRenderTarget is split

A resource's count is in its header (`Common`), and after this decision only the game thread changes it.

- `D3DResource_AddRef`, `D3DDevice_GetBackBuffer` and `D3DDevice_GetDepthStencilSurface` are direct: they change a
  count and read the three device surfaces, which only `Direct3D_CreateDevice` and `D3DDevice_Reset` set.
- `D3DResource_Release` is split: with more than one reference left it takes one off and answers the new count on
  the game thread, which is all Jet2's function does then. A null resource, a count of zero or the last reference
  waits and runs Jet2's function (the destroy touches the device layer's tables and the renderer).
- `D3DDevice_SetRenderTarget` is split. The game thread keeps its own copy of the two bound targets (set again by a
  line added at the end of Jet2's `ResetSizes`). Its half takes the new targets' references, records the pair, and
  drops the old targets' references: by one on the game thread when others remain, else by waiting for the device
  thread and running Jet2's `Release` (a texture's surface that only the device still held: the wait is exact, and
  the title has none a frame). The replay's half is a function added to Jet2's file, `jet2dev_bind_targets`, which
  stores the two targets and sets the viewport from the colour target as Jet2's function ends.

### D15. The two bars are answered from the game thread's target

`HostWindowBar` and `HostHudBar` ask whether the bound colour target is wide. A function added to Jet2's file,
`jet2game_bar(colour, hud)`, answers both from the target the game thread bound last: `s_wideScale`, `s_menu`
(`Present` writes it on the game thread while the device thread has nothing to play), and the target's `wide`
computed from its header and the scene-target table by `HostSizeOf`, which is how `ColourTarget` set it. The
scene-target table changes only in creates and releases, which run on the game thread with the ring empty.

### D16. The check mode checks the halves

In check mode each split entry runs Jet2's function as before and compares its own answer with Jet2's: the lock's
pointer, the release's count, the bound targets after `SetRenderTarget`, the bars' values. A difference is counted
and the calls line gives the count (`N answers differing`), which must be 0. The check mode makes a dynamic draw
through the same `UP` conversion that thread mode records, at once, and does not look at its list of reads at a
lock of a dynamic buffer or at `SetRenderTarget`, since thread mode no longer waits there. Its picture against
inline mode's shows that the conversion draws the same.

### D17. The ring publishes in groups; the state compare makes one pass

From the capture of thread mode (`gxm-m30b`): the ring's functions take 2.86 ms a frame over both rings (0.34 before
the call ring existed) and `StateShadow::flush` 1.26 ms.

- `Ring::commit` no longer publishes each record. The producer publishes at `wake()` (every `wake_every` records, a
  frame's end, before it waits) and at a new `publish()`, which the call engine calls after a record that can draw
  and the GXM recorder after a draw. The consumer publishes what it popped every 16 records and whenever `front()`
  finds nothing, with the same sleeping protocol as now at those points. A record is seen at most `wake_every`
  records later than today, and a producer that waits has published first.
- The call ring's group is 16 records (`DeviceThread::kGroup`), and nothing publishes a part of one but a frame's end
  and a wait (2026-12-24). Before, it woke at every fourth record and published after each record that can draw: about
  a thousand wakes of three barriers a frame, 0.8 ms of the game thread in the market of Dogenzaka Hill (capture
  `m31i-crowd`), to give a device thread that is idle 40 % of the time its records some microseconds earlier.
- `StateShadow::flush` first compares the two arrays whole, in one pass with no branch inside (NEON on the Vita),
  and walks the blocks only when that pass found a difference. (Replaced on 2026-12-24 by the marks of D4.)

The call ring's default becomes 256 KB: a frame's records (138 KB, more with D13's copies) then fit, and the game
thread is not stopped by a full ring before `Swap`.

## 12. Phase 2, second part: the frame in flight (2026-12-23)

After section 11 the game thread waits for the device thread once a frame, in `Swap`, and then runs Jet2's
`Present` itself. This part removes that wait: the device thread plays frame N, `Present` included, while the game
thread updates and records frame N+1. A frame is then max(update + recording, replay) on the processor: with
`gxm-m30c`'s numbers about 15 ms where it is 21, and the GPU's fragment time (17.4 ms with the bank of M29a's
task 5) is the next limit, near 57 frames a second in the flyover.

### D18. Present has a device part and a game part

`Present` gets a parameter that says which parts run (both by default), and its statements are bracketed by
anchored edits; no statement moves and none is rewritten.

- **Device part**, played from a record, `PresentFrame`: the scene's end, the screenshot family, `g_gpu->EndFrame`,
  the render-scale picture, the slow-draw test, `g_gpu->Present`, the GXM line, `s_hdrShowing`, the frame count
  `s_swapCount`, `HostTextureFrame`, `HostWatchFrame`, `jet2::device::frame_end`, `GeometryFrame`, and the timing
  lines at the end of the function (the hitch line, the window title, the slow-frame line and the line every two
  seconds) with their statics. `work` in that line is then the device thread's frame.
- **Game part**, run by the game thread right after it wrote the record: the watchdog's time, the pacing
  (`s_next`, `WaitUntil`), the game's own frame count, the fast mode's vblank callback, the mission skip, the menu
  and stage flags, the tick count, the test, input-log, Discord, sync and flight-recorder lines, the event pump and
  `ApplyDisplaySettings`. The frame-phase marks and the calls line (`jet2::calls::frame_end`) are the game
  thread's too.
- In `inline` and `check` mode, off the game thread, and in a frame that is not in flight (D21), `Present` runs
  whole, as today.

### D19. Three values cross with the frame

| Value | The game thread's | The device thread's | How it crosses |
|---|---|---|---|
| menu and stage flags (`s_menu`, `s_stage`) | its own copy, written by the game part; read by `TestFrame`'s start of play, `HostHudAway` and D15's bar | `s_menu`, `s_stage`, read while drawing | a record, `FrameFlags`, written after the game part and so played after frame N's `PresentFrame` and before frame N+1's first draw |
| frames shown | its own count, for `HostFrameNumber` and the vblank callback's data | `s_swapCount`, for the reports, the dumps and the draw-skip test | each part counts its own |
| ticks of the logic (`s_ticks`) | `s_ticks` | a copy, for the frame digest | a record, `Ticks`, written at a draw's sync point when the count differs from the one last sent |

Whole `Present` (inline, or a frame not in flight) writes both copies of each.

### D20. One frame in flight

`Swap` in thread mode: the sync point, the `PresentFrame` record, the game part, the `FrameFlags` record, then the
ring's `end_frame()`: it wakes the device thread and returns when the frame before this one has been played to its
end. So the game thread is never more than one frame ahead, and the ring never holds more than two frames (its
default becomes 512 KB). `HostSkipDraw` is the game thread's own (pacing and ticks) and becomes direct.

### D21. What still waits, and frames that are not in flight

- Every waiting entry and every memory announcement (D8) waits until all records are played, the frame before
  included. On the title none is called in a steady frame after section 11.
- Pending display settings: the game part waits until all records are played before `ApplyDisplaySettings` changes
  targets. A pending change of the tick rate: `HostSkipDraw` waits the same way before it applies it.
- Jet2's test switches that read the game's clock inside the device part (`JSRF_SHOT`, `JSRF_CAPTURE`,
  `JSRF_BURST`, `JSRF_REPORT`): when one is set, no frame is in flight (`Swap` waits and runs `Present` whole), and
  the log says so once. `JET2_FRAME_IN_FLIGHT=0` does the same, for measurements.
- A report or a burst asked for by a key is of the frame the device thread is on.

### D22. The check mode looks one frame further

A draw's bytes are now read up to a frame later. Check mode keeps the list of a frame's reads (D10) until the
`Swap` after the next one, where thread mode has finished that frame, and hashes them again there; a waiting entry
or an announcement still checks and empties everything. `check 0 changed` then covers the game's update as well.

### D23. Evidence

PC tests as in section 5, with a fake `Present` that records which part ran on which thread and what each read of
the three values of D19. On the device: the calls line (waits a frame 0 outside loads, `frame wait` in ms, ring
full 0), the phases, `check 0 changed`, pictures, and the digest once two runs of one build agree (the control of
section 4 failed on the title: what the flyover draws depends on how many ticks the load took; the cause is being
looked for with `JSRF_HASHLOG`).

Risks: a static that both parts touch and this section does not name (the reviewer checks every static `Present`'s
call tree reads against the survey's table B.7); and latency: with three stages each a frame ahead (game, device,
renderer) a button press reaches the screen later than today. `queued to shown` and a new `recorded to shown`
figure show it; if it is felt, the renderer's own frame in flight is the one to give up.

## 13. The boost (2026-12-24)

### D24. A frame of a boost waits for nothing

A boost draws the scene into a texture, lays it over the screen twice and shrinks it into a small picture. Jet2's calls
for it were eight waits a frame. None is left:

- `HostShrinkScene` is recorded. It names two textures the game keeps while a stage runs, and Jet2's function reads
  nothing of the game's. The drawing itself is at the end of the frame (`device_patches.py` `BOOST`): one scene of the
  small picture after the game's last draw, where it used to end the screen's scene and make another load its colour
  and depth again. The picture is blurred as it is made (`device/shrink_shader.h`), so the ripple reads it once where
  it read it 17 times for each pixel of the screen.
- `D3DTexture_GetSurfaceLevel` is direct. It makes a header of its own from the texture's and counts one reference,
  which only the game thread does (D14).
- The last reference to such a header, dropped when `SetRenderTarget` replaces it, is recorded (`ReleaseSurface`). The
  game thread first takes the texture from the header and drops the texture's reference itself, so the device thread
  changes no count. This holds only for a header without memory of its own whose texture has another reference
  (`jet2game_take_parent`); every other last release waits as D14 says.
- The quad of the ripple keeps its buffers and is written in place (`game_patches.py`), so it is a dynamic buffer
  (D13). Its two buffers were freed and made again every frame.

## 14. Two more threads (2026-12-24)

### D25. The encode thread records the GXM draws

The device layer's `gpu.h` calls used to decide a draw's alpha test and blending, place its constants and write its
record, all on the device thread. Now the device thread writes a packet with what changed since the draw before into a
second ring of the same kind (`gxm/packets.h`), and the encode thread does the rest (`gxm/backend.h`). The packet carries
copies of everything the encode thread reads that the device thread may change later. `JET2_GXM_ENCODE` chooses between
`thread`, `inline` (the device thread records its draws itself) and `check`, which also sends every draw whole and
compares.

The frame waits for this thread, so it is not pinned to the fourth core: the system's own threads run above ours there
and took nine tenths of it for 35 seconds of a run. It may run on every core but the game's. Without CapUnlocker the
device thread records.

### D26. The stage's list is made by a job

`StageBin::ListSorted` and the visibility tests of the stage's object walks run as a job on core 2, started when a
camera's draw passes begin (`game/stage_list.h`). The job works on copies of the view, the visible regions and the view
volume. When the game asks for the list, those are compared bit for bit with the real ones; if one differs, the game's own
code runs. The job ends at the latest with the camera's draw passes, and whatever frees a stage's data ends it first.
