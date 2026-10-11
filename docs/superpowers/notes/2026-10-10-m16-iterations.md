# M16 iteration workflow

The user's October 10 steering asks to shorten iterations. The acceptance
contracts in M16-D1 remain unchanged. Exploratory candidates now have a
separate build/deploy/compare path:

- `JSRF_VITA_BUILD_TARGET=native-self` builds the native SELF and matching
  ELF/symbols and adjacent `sce_sys` metadata without smoke/VPK packaging. Both production and Razor modes
  retain shader validation, configuration, warning policy and dependency
  tracking. The default still builds every package.
- `scripts/vita_trial.ps1` freezes the SELF, optional matching ELF and
  adjacent symbols/app metadata outside the repository, then launches through host0.
  It records digests, the local snapshot manifest, memory setting, separate
  staging/execution time, launch result and directly fetched device log.
  It refuses an active application before creating output or staging data.
  It does not change memory mode, serving root, clocks or watchdog limits.
- Every exploratory run gets a unique fresh warm-userdata directory. Keep
  the same snapshot and audio policy for both sides. Build the next candidate
  while the frozen one runs; do not overwrite its executable or symbols.
- Use 40 virtual seconds to cover title windows ending 2,251–2,341; use 50
  for early garage ending 2,851–2,941. These selections exclude cold shader
  admission. The full opening route and later camera views need 60 seconds.
- `tools/frame_windows.py` sums host-monotonic elapsed time over identical
  complete 30-frame windows, rather than averaging rounded FPS samples.
  Its JSON lists every selected window. Missing phases, repeated runs and
  nonpositive durations are errors; a failed comparison creates no report.
  Explicit phases permit short exploratory runs. Hashes, images and audio
  checks remain separate full-route qualification for promising candidates.
- Windows `scripts/build.ps1` accepts `-Target` and `-TestRegex` for focused
  builds/ctests. Omitting them retains the full default build/suite. Keep
  presets in separate PowerShell processes and full milestone verification.

The first direct-SELF launcher test omitted `sce_sys/param.sfo` and ran as
the launcher's `NPXS10999`, rather than `JSRF00002`. That package's timings
are excluded. The fast build now stages the same SFO/LiveArea metadata as
the VPK, and the trial launcher requires and freezes it beside `eboot.bin`.

## First shortened trial

The rejected 16-lane CPU candidate used the same O1 renderer, fresh snapshot,
default 315 overrides, audio, default clocks and Console Size setting as the
32-lane production reference, without hashes, readback, WAV or observers.
Its VPK SHA-256 is
`6176b02143200e1f90ede6bed1683fc24ff3917e6fdd1578df6a1dc97be8509a`;
ELF `e20542314db3f2fe2871041041498ffeedc0328e2f6d68be360af0fba1bb217c`.
The strict synthetic Vita batch probe passes 11 cases and 627,147 assertions
with zero skips. Windows and GCC/Clang parity checks pass; ARMv7 compiles,
and AArch64 remains unavailable.

The 50-second game run exits normally after 2,997 frames at 302,295 ms.
The launcher records 305,224 ms execution and 24,623 ms staging. The previous
60-second original baseline finishes at 466,307 ms: shortening this trial
saves about 35% of execution time. This is a workflow comparison between
different route lengths, not a runtime speedup claim.

Matched title windows: 3.62177 to 3.57942 FPS (-1.17%). Matched early garage
windows: 3.51288 to 3.49569 FPS (-0.49%). The smaller batch is not retained;
the runtime returns to 32 lanes. No full-route hash/image qualification is
claimed for this rejected candidate.

Snapshot staging transfers about 104 MB and still takes roughly 25 seconds.
Changing userdata storage would require a matched baseline and verified
filesystem behavior. No speculative host0 userdata/probe path is adopted.

## Rejected fragment compiler trial

A private source-tagged O3 direct-fragment trial retains O1 fixed vertices,
generic fragments and presentation; numeric compiler settings are unchanged.
Its frozen CPU runtime matches the preceding shared-broadcast trial, so the
comparison isolates this fragment policy. The VPK SHA-256 is
`43e6709a259962e10ebbc7dfd2420274037899c4c439ace6e2b1271f542ef5b9`;
ELF `87384e74deacdb793cdda6111eb61dffddd999212bacfd1fa0d6c336bcf67811`.
It completes the full opening route at 470,891 ms. Matched title windows
measure 3.67512 to 3.65197 FPS (-0.63%); garage/later windows measure 3.54330
to 3.55035 FPS (+0.20%). This does not establish a useful gain, and the public
compiler policy stays O1.

The six O3 pixel cases pass 1,960 assertions. An isolated eight-retained-
program budget case passes 38 assertions with a 161 MiB guest reservation,
7 MiB free user memory and a 512 KiB launcher stack. Running the budget case
after the six pixel cases fails the guest reservation because the retained
vitaGL contexts have already consumed memory; this combined run is not a
pass. No full game hash/image qualification is claimed for the rejected O3
package. Cache identity was isolated by source tags in a private wrapper.
