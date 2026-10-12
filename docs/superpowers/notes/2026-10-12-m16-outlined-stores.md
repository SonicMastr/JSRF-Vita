# Outlined dword-store fast path experiment

The actual v45 helper still pushes four registers and calls note_write before
every dword write. The newer private RED probe preserves the same emitted
instruction shape under-Os. Nine alternating2,000,000-call rounds, a1KiB L1
working set, verified core0 and333MHz readback give143365/142817 us (0.3822%);
the unchanged5% gate fails as expected.32 exact cases cover all7 store kinds,
unaligned writes, raw zero/NaN bits, nonzero guest base, complete adjacent
bytes and tracking address/size/old-byte order.

Inline-hook-only retryv2 gains7.5213% locally but stays private. The earlier
[rejected inline experiments](2026-10-12-m16-dword-stores.md) remain relevant:
local timings depend on caller/working set, and duplicating dword helpers
previously grew actual text21.38% without improving FPS. Do not adopt the
inline hint from this short loop.

Privatev3 keeps store32 outlined and separates its tracked helper. With no
hook, it writes through the current guest base directly; with a hook, it
executes the original before-write check and memcpy in a noinline helper.
Other store kinds and the translation size profile are unchanged. Exact
cases still match; median144812 to103794 us is28.3250% faster locally,
passing5%. Own source, binaries, assembly and hashes are indexed under
Desktop/jsrf-razor. v1 had no report output and supplies no timing evidence.

## Public ARM behavior and actual JSRF

The public ARM implementation keeps the optional tracking body in a separate
noinline helper. The guest base is resolved after the callback, as before;
the callback may change that base. Other compilers and store widths retain
their previous implementation. No always-inline hint, fast-math setting,
allocation, clock change or shader change is introduced.

The public v4 device probe passes 36 exact cases, adding four alignments of
a callback that changes the guest base. Nine alternating rounds on verified
core 0 at 333 MHz give medians of 146701 and 110902 us: 24.4027% faster in
this local loop, passing the unchanged 5% gate. Quick x64 recomp checks pass
40 cases / 1319 assertions. GCC, Clang and the FMA-disabled portable profile
pass; ARMv7 compiles. AArch64 is skipped because its compiler is absent.

Actual JSRF CPU v47 and separate GPU v48 each complete the 50-virtual-second
warm route with 86227 GPU draws, 9575 CPU fallbacks, 11000 opaque-specialized
draws and unchanged guest peaks (100737024 reserved, 93237248 committed).
Configuration restoration is exact and the application is absent afterward;
the wrapper does not observe the game's exit code. Shader plans remain at
zero pending and zero attempted.

CPU v47 retains 226038 PC samples over 567.683 ms and resolves 1251 functions
against its own SELF and runtime fingerprint. Store32 plus note_write sample
share falls from 10.4732% in v45 to 9.1007% in v47. These are sample shares,
not exclusive function durations. Actual CPU executable text grows by 318
bytes (0.003216%); data and bss are unchanged. The garage windows at frames
2821/2881/2941 are 15.02/15.33/15.17 FPS, versus 15.04/15.40/15.12 in v45.
No whole-game frame-rate gain is established.

GPU v48 retains its own 15387064-byte SGX and matching SELF/ELF. The native
loader reports zero data errors and zero warnings; unsupported GPU SQLite
export is recorded separately. GUI inspection and replay remain unverified.
Its uncaptured garage windows are 15.25/15.16 FPS versus 15.25/15.12 in v46.
The capture-affected 2821 window is excluded.

Raw CPU and SGX, source overlays, binaries, local controls, reports, shader
cache and hashes are indexed in Desktop/jsrf-razor. V47's cache was copied
after the separate v48 run with explicit provenance; shader sources are
unchanged. Timed PFT stop synchronization and PMON correlation remain open.
Whole-route protected images, hashes, audio, production memory and stable
60 FPS remain unqualified. This adopts a measured local CPU optimization.

The final public-header native-self build is warning-free. Its SELF is
byte-identical to captured CPU v47, and every allocated ELF section matches
in address, flags, size, alignment and content hash. Debug sections are not
part of that section comparison. The independent public-build package and
comparison script are indexed beside the captures; no private include
overlay is needed to reproduce the adopted executable.
