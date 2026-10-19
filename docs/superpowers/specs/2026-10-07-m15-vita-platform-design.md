# M15: The game on the PS Vita — Design

- **Date:** 2026-10-07
- **Status:** Implemented and verified on the connected devkit in Console Size mode for the opening route. Physical audibility, other levels and a separate retail Vita remain unverified (device-validation note). The route follows M13 §3 and the user's direction of 2026-10-07: "go all in on a vita port right now".
- **Parent specs:** M13 (`2026-10-07-m13-vita-port-design.md`, §3 sketches M15), M14 (`2026-10-07-m14-native-runtime-design.md`: `jsrf-native`, the guest block, the cross-host compare, the overrides).

## 1. Goal

`jsrf-native` runs on the PS Vita. A VPK built in WSL from the user's own translation boots the user's game files from `ux0:data/jsrf/`, draws through the GLES2 renderer on vitaGL, plays sound, reads the Vita's buttons, and reaches the title and the garage. A deterministic run on the device writes the same hash log as the PC's. Speed is measured here and worked on in M16 (the Cortex-A9 hot paths).

### 1.1 Exit criteria

1. **It builds.** `scripts/vita_build.sh` with `JSRF_RECOMP_DIR` builds and packs `build/vita/jsrf.vpk` (title ID `JSRF00002`) with warnings as errors, besides the smoke app. The VPK holds the translation of the user's XBE, so it is never committed or distributed (AGENTS rule 3).
2. **It boots on a Vita** (the user's device, or Vita3K when the user has installed it): the log reaches `calling XBE entry point`, the title's files open, and frames are presented. A stop names its cause in `ux0:data/jsrf/jsrf.log` (a `TRAP` line, `CRASH`, `game:`).
3. **It plays.** The logos, the warning and the title are drawn at the Vita's 960×544 with the 4:3 frame centred; `new_game.txt` reaches the garage; the buttons drive the menus; the title music plays.
4. **It matches the PC.** A deterministic run configured on the device (`jsrf.cfg`, D2) of `new_game.txt` for 60 virtual seconds writes the hash log a PC's `jsrf-native` writes, compared with `--hash-compare` (spec M14-D10).
5. **Speed is known.** The log's frame lines give the device's frame rate at the title and in the garage, and a profile names the functions M16 starts with.
6. **Docs.** README (the Vita section: building, installing, the files the user copies, what has been seen on a device), AGENTS and this spec.

The Vita native host reports FPS every 30 presented frames so that title and
garage windows can be measured at the current low speed. Other hosts retain
600-frame windows and their existing pacing requirements. FPS counts actual
presents, including render execution and display waits; hash calculation,
protected readback and private observers must be excluded from performance
baselines. QPC drift in unpaced deterministic mode describes virtual time
relative to wall time, rather than clock accuracy in normal mode.

M15-D6 retains the kernel's 59.94 Hz source for guest pacing, clock behavior
and vblank callbacks, and disables vitaGL's additional display vblank wait.
VitaGL still owns GPU/display-queue synchronization. The production bounded
recording run renders through the garage and exits 0 with this configuration;
its timing baseline and package identity are in the performance note.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M15-D1 | **One more Vita target.** `cmake/vita_build.cmake` adds `xapi`, `xd3d8`, `xdsound`, `host_common` and the `jsrf-native` executable (with `game_recomp` from `JSRF_RECOMP_DIR`), self-signed `UNSAFE` (vitaGL needs contiguous memory and DMA) and packed as `jsrf.vpk`, title ID `JSRF00002`, with its own placeholder LiveArea. The smoke app stays (`JSRF00001`). Without `JSRF_RECOMP_DIR` only the smoke app and the libraries build. | The Vita runs the same `jsrf-native` as the PC; only the platform files and the entry differ. |
| M15-D2 | **Files and options on a device with no command line.** Everything lives under `ux0:data/jsrf/`: `game/` (the user's extracted disc: `default.xbe` and `Media/`), `userdata/` (the HDD partitions and the `Z:` cache), `jsrf.log`, and an optional `jsrf.cfg`, one command-line option per line, which the Vita entry reads into the same `parse_cli` (so `--deterministic`, `--run-for`, `--input-script`, `--hash-log`, `--hash-compare` work on the device). The defaults: `--xbe ux0:data/jsrf/game/default.xbe --userdata ux0:data/jsrf/userdata --log ux0:data/jsrf/jsrf.log --renderer gles2`. The symbols ship in the VPK (`app0:symbols/`); they are committed facts, not game data. | The PC's options and checks carry over unchanged, and a device run can be the other half of a cross-host compare. |
| M15-D3 | **Paths.** Every file the host opens goes through `xplat`'s Vita path mapping (`common/vita_path.h`) or is already a device path (`ux0:`, `app0:`): `host_common`'s `std::filesystem` checks, `log::init`, `read_file` and the symbol loader take device paths, and a Vita `platform.cpp` gives `executable_path` (`app0:/eboot.bin`), `current_thread_id` (`sceKernelGetThreadId`) and descriptor writes through newlib's `write` (its file descriptors are not kernel handles; Vita notes §4). The logger mirrors crash messages to stderr and the open log. | The kernel's own file I/O already maps paths; the host code around it must too. |
| M15-D4 | **The guest block is one 161 MiB memory block** (`sceKernelAllocMemBlock`, `0x0A100000` bytes, spec M14-D1), backed whole, the 29.5 MB hole between the image and the arena included: the Vita cannot reserve without backing. It is allocated at boot before vitaGL. Installed newlib allocates its heap before `main`, so its link-time override is set from PC measurements rather than adjusted after the guest allocation (memory note `2026-10-09-m15-memory.md`). The native heap starts at 64 MiB; the main stack and vitaGL's remaining-RAM threshold also come from measured budgets. The threshold counts memory still free after the already backed heap and guest block. Device validation must confirm that these allocations fit. If the guest block cannot be had, the start is refused with its size in the log. A smaller allocation requires a separate layout decision: reducing only the arena leaves the kernel-state slot at `0x0A000000` and still requires the full block (`native::kGuestBlockEnd`, M14-D1). If the measured budget cannot accommodate it, design and verify the smaller layout on both the PC and Vita before changing it. | One block keeps the layout of every other host, so hash logs compare (M14-D1). |
| M15-D5 | **Threads and their stacks.** A guest thread's host stack holds the translation's C++ frames (spec M14-D8): its size on the Vita comes from a measurement of the deepest translated call chain on the PC (the stack used by `new_game.txt`'s 60 s, with a margin), through `Config::host_thread_stack_bytes` (M14b); the guest stack size remains independent. The vertex workers (`VertexWorkers`) take the Vita's application cores minus the game thread. `thread_local` (the `Cpu`, the kernel's thread state) is checked on the device first. | SDL's Vita threads default to 64 KiB, far below a translated call chain; the guest stack size has nothing to do with it. |
| M15-D6 | **The renderer.** GLES2 on vitaGL (spec M13 §3), the default on the Vita. The 640×480 frame is presented at 960×544 with its 4:3 shape (725×544, centred); rendering above 640×480 waits for M16. Programs are cached as vitaGL program binaries under `ux0:data/jsrf/shaders/`, keyed by both shader texts, attribute bindings and the linked archive. Exact identity, checksum, framing, metadata and SDK checks precede import; rejected entries compile from source. Serialization is enabled only for a verified archive build (Vita notes §2); other builds compile each start. The open problems of `docs/superpowers/notes/2026-10-07-gles2-vita-notes.md` §3 are worked through on the device, each closed in that note. | Shader compilation on the Vita can take seconds per program; actual compile time and cache rendering must be checked there. |
| M15-D7 | **Input.** The Vita's pad maps to Xbox pad 1 (spec M4a-D5's map extended): the D-pad, the left stick, the right stick, ×/○/□/△ as A/B/X/Y, Start and Select as Start and Back, L and R as the left and right triggers (fully pressed), and the rear touch panel's left and right halves as White and Black; the stick clicks on the front touch screen's lower outer quarters (the bottom quarter of its active height, and the outer quarter of its width for each side). Active bounds come from `sceTouchGetPanelInfo`; contacts outside them are ignored. | JSRF needs both triggers (spray, camera); White and Black are rarely used. |
| M15-D8 | **Audio** through SDL's Vita audio at 48 kHz stereo (`xplat_audio_open`), as on the PC (spec M6). | The shared tone path is tested on the desktop; device playback is Task 9. |
| M15-D9 | **Ending the process.** `end_process` flushes the log and calls `sceKernelExitProcess(code)`; a crash on a guest thread is caught where the Vita lets it be (an exception handler through `sceKernelRegisterExceptionHandler` if the SDK allows, else the log's last line) and named in the log. Holding Start and Select for 2 s ends the run (exit code 0, `user quit`). | A device has no console; the log is the only report. |
| M15-D10 | **Verification on a device.** Nothing in M15 is done until it has run on a Vita: the connected devkit operated through TMServer (the user directed the session to test it), the user's device through VitaShell and returned logs, or Vita3K installed only with the user's permission. Devkit Size memory does not establish retail fit; console-sized memory must also be checked. The PC side: `jsrf-native` on Windows and Linux with `--renderer gles2` where a GL ES context exists, and the cross-host compare with the device's hash log. | The desktop cannot see vitaGL's departures or the Vita's memory limits. |
| M15-D11 | **Transcendentals.** The x87 sequences off the hybrid host use `std::` (spec M13-D12), whose results may differ between the PC's C library and VitaSDK's newlib: a device run that diverges from the PC there is fixed by giving `game::x87`'s portable bodies one implementation for every non-hybrid host (the same code, not the C library's), checked against the hybrid host's exact results in unit tests. First, count how often the game reaches both these sequences and the translation's portable x87 instruction bodies in `new_game.txt`; otherwise a run with no overrides would miss the library calls. | Hash logs must compare across hosts (M14-D10). |

### M15-D12: reference CPU SSE estimates

The frame-1 device comparison first differs at `0x0022E5D4`, written by
`0x001BAF70`'s camera matrix path using RSQRTSS/RCPSS. M10-D1 allows different
estimate bits between backends; that allowance cannot meet M15's exact hash
criterion. A native Vita build therefore uses tables captured from the PC CPU
that produces its hash reference. The x86 paths retain their hardware
instructions and the hybrid's A/B behavior. Builds without a profile retain
M10-D1's accuracy contract.

`tools/sse_estimates/capture.cpp` measures RCPSS and RSQRTSS using no game
data. It checks all mantissas in both exponent parities and both edges of
every table bin at every exponent and sign, including exceptional values.
It refuses CPUs whose results do not fit the representation: the high 12
input mantissa bits plus exponent parity select 16-bit output mantissas,
with 11 trailing zero bits and the exponent restored separately. The two
tables occupy 24 KiB. Exceptional-value rules follow Intel's SDM instruction
entries; the normal-value table and exponent formula are verified hardware
measurements, rather than a claim that Intel and AMD estimates match.

`scripts/vita_build.sh` captures and verifies this profile with the host C++
compiler whenever a translation is built, then passes its generated header
to the core and translation. `JSRF_SSE_ESTIMATE_PROFILE` can name a profile
captured earlier on the reference PC, for a cross-build machine with a
different CPU. The generated header stays in the build directory. A hash
reference from another CPU needs that CPU's profile. This changes estimates
in translated instructions and decompiled overrides together.

### M15-D13: floating-point control and invalid arithmetic results

Frame 2,161 first differs in two flushed denormals and 36 NaN signs in the
heap, while globals and the game object match. The device probe in
`notes/2026-10-10-m15-floating-point.md` finds FPSCR `0x03000000` in both main
and fresh SDL threads. Native installation and each guest thread's first CPU
initialization clear DN, FZ and rounding mode, retaining status flags.
The guest's initial MXCSR uses gradual underflow and round-to-nearest.

Translated scalar/packed SSE add, subtract, multiply, divide and square root,
and scalar Float4 arithmetic, share helpers which preserve operand NaNs in
SSE order and give newly invalid operations negative FP indefinite
`0xFFC00000`. ARM's positive default NaN cannot satisfy the heap hashes.
The PC paths retain their existing hardware arithmetic. (Amended 2026-10-18:
the PC keeps the hardware's ordinary results but resolves a NaN result by the
same SSE rule, in Float4's SSE backend and in the translation's helpers. A
compiler may swap a commutative ADDPS/MULPS or ADDSS/MULSS, which picks the
other NaN when both operands are NaN: `dogenzaka_stage.txt` showed it at frame
11,459, `notes/2026-10-18-recomp-table-coverage.md`.) This extends M9's
NaN exclusion for these scalar/SSE paths; ARMv7 NEON remains disabled because
its flush behavior is independent of FPSCR.FZ. Full-route verification remains
required; the representative device probe passes before declaring parity.

Frame 2,554 isolates another NaN sign at `0x05C92DA4`. The original vector
normalization at `0x00044C40` multiplies infinity by zero through x87;
`0x000464AE` stores the propagated NaN in the object. Translated x87 add,
subtract, multiply, divide and square root use double-result helpers to give
newly invalid operations on numeric operands negative indefinite as well.
Existing operand NaNs retain their hardware result; this correction does not
extend the contract to arbitrary x87 NaN payload-selection differences.

### Device implementation rulings (D2, D3, D5, D6, D9)

- TMServer/newlib can supply a second leading `host0:.../eboot.bin` argument;
  the Vita parser skips this specific launcher argument before normal parsing.
- Vita newlib lacks realpath support. Cache-relative paths use lexical
  relative paths under the iterated cache root; same-file option checks use
  normalized, case-folded device paths. Desktop canonical checks remain.
- The installed pthread archive must be linked with whole-archive flags:
  otherwise weak libgcc references remain unresolved and emulated TLS is
  shared across SDL threads. Device CPU isolation passed after strong linkage.
- The shader compiler uses an explicit O1 safe profile, included in program
  cache identity. The smoke launcher uses a 1 MiB stack after a measured
  compiler overflow at 256 KiB. All three native programs cold-compile in
  Console Size mode on the 512 KiB launcher stack; O3 with sufficient stack
  has not been compared. Present uses two bounded
  triangles because vitaGL's viewport does not clip an oversized triangle.
- The frame byte arena explicitly grows by 1.5 times capacity, or the larger
  request, across STLs. The title's libstdc++ doubling failed while old and
  replacement buffers coexisted, with only 25,053,592 live heap bytes before
  the request. Its bytes, alignment and recorded ranges remain unchanged.
  Subsequent frame reservations estimate aligned vertex/index bytes only,
  capped at the preceding arena size for shared ranges. One-time texture
  uploads grow their own frame but do not inflate several queued frames'
  initial reservations (device memory note, title allocation trace).
  Below 1 MiB, the draw-only hint has a 12.5% margin aligned to four bytes.
  Larger hints use the next MiB boundary directly, bounded by the vector's
  maximum size. Applying both margins overshoots an 8 MiB title payload
  into a 9 MiB reservation that fails on the device. Existing storage large
  enough for actual preceding draw bytes remains unchanged.
  The texture cache records each mip in separately owned immutable storage;
  queue drops transfer its ownership without pixel copies. The legacy arena
  upload API remains valid. SDL packs owned mips into its transfer buffer;
  GLES2 uploads texture snapshots directly. The desktop allocates a vertex
  buffer for the draw arena; Vita uses separate draw-relative vertex and
  index uploads, keeping patched vertex-program offsets stable (Vita notes).
  The frame queue retains at most one cleared spare frame, preferring its
  larger arena, from completed or dropped frames after their resources have
  been transferred. The next recording acquires it when its first command
  begins, after intervening guest work has allowed rendering to finish. Every record
  and owned snapshot is cleared before reuse; vector capacity remains.
  Existing storage large enough for the last actual draw bytes is kept
  without reallocating for the spare-capacity hint. Pending queue capacity
  stays two, and protected probe frames retain their existing semantics.
  Arena capacities of at least 1 MiB round up to MiB boundaries, bounded by
  their maximum size. Nearby large frames can then reuse the same capacity.
  A cleared arena releases inadequate old storage before reserving larger
  storage; populated arenas preserve bytes and their normal failure guarantee.
  The measured 3,597-frame desktop route peaks at 8,307,388 draw bytes.
  The Vita producer permits three fresh recordings, then waits for completed
  storage through a separate queue condition. Readiness is explicit: a
  clear-only frame with no arena also releases a recording slot. This bounds
  fresh allocation churn under the fixed newlib heap; desktop acquisition
  remains nonblocking. The queue lock is released during waits, and no kernel
  or guest code runs under it. Only one spare remains, so draining frames can
  reduce recording/rendering overlap; device FPS must measure that cost.
  The token watchdog remains ten seconds, with no artificial clock progress.
  Queue destruction requires producer/consumer calls to have finished; native
  device exits still terminate the process rather than joining blocked calls.
- Platform sleeps round positive delays up to microseconds and correct against
  their deadline; zero-delay calls are invalid on the device. All Vita entry
  returns, including native startup failures, flush diagnostics and use
  `sceKernelExitProcess`, avoiding newlib freeing a still-mapped VitaGL heap.
- The native vector interpolation override accepts packed inputs and outputs:
  the title passes guest address `0x075D6C2A`, and the original `0x0014C8B0`
  uses unaligned-capable `MOVSS`. Copy vectors through aligned locals instead
  of dereferencing potentially unaligned `Vector3` components (device
  validation note, exception `DFSR=1`). Arithmetic order and overlapping
  input/output behavior stay as in the original.

### Option-file syntax (M15-D2)

The shared parser accepts `--options <file>` on either host. Each nonblank line holds one option and, if needed, its value after the first space or tab. Values are literal; spaces inside paths are preserved, and shell quotes are not interpreted. Leading whitespace before an option or `#` comment is ignored. Both LF and CRLF are accepted. A missing optional file supplies no options; a path that exists but cannot be read is an error. Files are applied in their named order before explicit arguments, so explicit single-valued arguments win regardless of where `--options` appears. An option file cannot include another option file: `--options` inside it is an error naming the file and line.

## 3. Order

1. The Vita target builds and packs (D1), with the entry, the options and the paths (D2, D3), and a Vita `platform.cpp`; the PC's `jsrf-native` reads `jsrf.cfg` too, so the option file is tested on the PC.
2. The memory plan (D4) and the thread stacks (D5), from measurements on the PC.
3. Input (D7), the exit (D9), the shader cache and the present at 960×544 (D6).
4. The first device run (D10): boot, title, garage; fix what the device shows.
5. The cross-host compare with the device (exit criterion 4), the transcendentals if they diverge (D11).
6. The speed measurement and profile (criterion 5), the docs, the review, then the PR.

## 4. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | 161 MiB is more than a Vita application can allocate in one block next to vitaGL's pools. | Measure the full guest block and remaining memory first (D4). A smaller arena alone saves no backing while the fixed kernel-state slot remains at `0x0A000000`; any smaller layout needs its own PC/Vita hash comparison. A second memory base would affect every guest access and is not planned. |
| R2 | The translation runs far below real time on the Cortex-A9. | Expected: M16 exists for it. M15 measures and profiles; it does not optimise. |
| R3 | vitaGL's translator rejects the combiner program (an 8-stage loop, 62 vec4 uniforms). | The GLES2 notes' fallback: unroll the stages in the source, or split the program by the number of active stages. |
| R4 | No device or Vita3K is available to the session. | Every step that needs one is marked; the build, the PC-side tests and the option file are done first, and the device steps wait for the user. |
| R5 | `std::filesystem` or `thread_local` misbehave on VitaSDK. | Replace the filesystem calls with `xplat` file calls (D3); `thread_local` is checked in the first device run, with an `xplat` TLS fallback. |
