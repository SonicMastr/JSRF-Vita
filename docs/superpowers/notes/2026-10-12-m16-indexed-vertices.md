# Indexed NV2A vertex recording

## Source and measured opportunity

`draw_recorder.cpp` validates the stream and copies min..max for indexed draws.
Captured case20 references 278 of788 vertices; case23 references42 of286.
Case17 references all840. The owned fallback previously transformed the full
copied span, including holes. Removing those holes reduces the raw stream and
fallback work without changing any vertex shader instruction or numeric limit.

The experimental `--gpu-vertices` recorder uses `IndexedVertices` after fan/quad
conversion. It preserves every drawable index occurrence and each referenced
vertex's exact bytes, assigning compact indices in first-use order. Dense
draws keep their original bulk copy. Scratch is reused on the recorder thread;
the frame owns final copies before the renderer receives them. Original guest
range checks remain before reads. U16 index65535 is valid. Normal CPU recording
retains its existing representation. The binding/intermediate guards still run
on every compacted draw; this does not grant either RSQ draw GPU eligibility.

Raw vertex bytes for cases20/23 become13,344/2,016 instead of37,824/13,728.
These counts do not establish an actual-game bandwidth or FPS gain. Scratch
also occupies host RAM; its whole-game peak and allocation costs need checking.

## Device evidence

Private sources, binaries, logs, identities and qualification reports are
under the external `jsrf-razor` profiling folder; no captured geometry or game
microcode is committed.

- `JSRF-Razor-indexed-compaction-v1-20261012`: first-use prototype, 37,792 exact
  referenced native outputs across all29 captures with FZ0/FZ1. Qualified
  copy/remap/admission/fallback3,899,651 ->3,288,245us (15.68% lower).
- `JSRF-Razor-indexed-compaction-v2-20261012`: independently frozen reusable
  public helper, exact referenced raw bytes and native output bytes. The same
  37,792 checks pass; decisions remain unchanged under both RCC policies and
  FZ settings. Qualified copy/remap/admission/fallback3,824,495 ->2,866,233us
  (25.06% lower). Both tests pin only their caller to core1 at333MHz, alternate
  three timing rounds of20 corpus passes and pass the unchanged5% gate.
- `JSRF-Razor-GLES2-indexed-compaction-v1-20261012`: incomplete three-way GPU
  replay. First21 cases, including case20, have0/255 difference against both
  the original raw draw and owned CPU pixels. Case21 needs frame65 but the
  fixture requested only1..64; the missing-image assertion exits1. This is
  explicitly not a full pixel qualification. A corrected full29 two-way
  replay requests58 frames and uses the public helper, retaining renderer
  limits and exact pixel equality.
- `JSRF-Razor-GLES2-indexed-compaction-v2-20261012`: all29 full640x480 RGB
  comparisons are exactly equal with the reusable public helper. The58
  original/compacted frames execute52 GPU draws/six CPU fallbacks, unchanged
  admission, and614,812 passing assertions. Comparison math adds20 passing
  assertions in each FZ setting. Own SELF/ELF, helper sources and archive
  identities were frozen before the next shared SDK rebuild. No new compiler
  call was observed; shader cache imports retain the qualified strict profile.

Actual JSRF CPU trialv29 reaches2998/run-for elapsed with unchanged
GPU86,227/CPU9,575 and guest peaks100,737,024 reserved/93,237,248 committed.
Configuration readback matches and the owned device application is absent.
The monitor's software-breakpoint exit is recovered by observing actual route
completion. Its own SELF/ELF and raw CPU captures are frozen together.

The garage PC capture has49,174 samples over540.643ms, matching symbol identity
and no native loader errors. Nv_kernel_25's sample share is2.64% versus6.06%
in v26's996.785ms window. These different short windows do not establish an
absolute timing saving. Partial profiled title FPS is2.55/2.60 versus2.51/2.54;
garage remains1.72-1.74. No meaningful whole-game FPS gain is established.

Late-title PFT contains3,802 named records/344 names over289.643ms, one
unresolved record, one warning and10 native loader errors reporting dropped
callgraph fragments. Its hierarchy is incomplete. The retained compaction
records show work exists on the game path, not a clean whole-frame cost.
Native error diagnostics remain in `qualification.json` and raw logs.

Fresh matching GPU traces, host-heap peaks, production
FPS/hashes/audio and complete NV2A coverage remain open. Isolated device
probes and Devkit Size profiling do not satisfy those acceptance gates.

## Actual GPU capture qualification

`JSRF-Razor-GLES2-GPU-vertices-v30-20261012` completes the2998-frame
JSRF route at333MHz with its own frozen SELF/ELF/cache/source. Configuration
readback is exact, the HUD is restored and the application is absent after
completion. The SGX native loader reports zero data errors and warnings;
GPU SQLite export is unsupported and GUI replay remains unverified.

PMON still fails native correlation with the message that its metrics group
must include Vertex and Fragment Processing Job Active. This controlled run
uses group0, low rate and stop2460, with SGX3060. A stable PMON copied before
the SGX trigger fails with the same message and is byte-identical to the final
PMON (SHA256 `3aa8753210e490fc5f62b7402d07a41841adee9b6b087f18283488fcb9b9aa3d`).
The later SGX trigger therefore does not cause this correlation failure.
Retain both copies and the native logs; this run does not qualify usable
PMON correlation, GUI replay or production performance. Further work must
inspect metric configuration/content instead of repeating timing variants.

## Development checks

The recorder test first failed at160 copied bytes instead of96. After
implementation, sparse index order, fan/quad conversion, dense retention,
repeated scratch use, bad index bounds and the full U16 endpoint pass. Related
vertex/draw/NV2A quick desktop checks pass177 cases/809,341 assertions. The
additional two recorder ownership/conversion checks pass38 assertions after
scratch reuse, guest temporary destruction and shader deletion. The
candidate Vita build is warning-free. Desktop results are development evidence;
Vita and actual-game results determine adoption.
