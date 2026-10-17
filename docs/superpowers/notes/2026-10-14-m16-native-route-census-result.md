# M16: broad native-route census260 result

**Reject blanket CPU routing.** Actual JSRF measurements show that removing GPU
admission across every supported native category adds more transformation work
than it removes. Keep large accepted geometry on the GPU while improving its
preparation/proof path. The complete-category trial avoids selecting a favorable
small-vertex tail or assuming a kernel's existence means it is cheaper.

One warning-free 28-step Vita build supplies both modes. The private selector
passes 116 host behavior checks and ARM Werror/code-generation checks. Mode0
keeps public255 GPU admission plus its existing fallback. Mode1 routes validated
owned non-point, non-auxiliary NV2A draws with upstream full-match native kernels
through unchanged complete CPU lowering. Pixel shaders, common VitaGL rendering,
shader payloads, numerical flags, memory limits and queue limits are unchanged.
There is no new production routing, numerical exception or state setter.

## Complete measured costs

Eight diagnostic frames1321..1328 contain 20 active full-code/layout categories.
There are 22 registered observer groups including startup-only groups; there is
no counter/table overflow, clock error or failed draw. Five category/frame
populations differ between runs. The table therefore reports independent
arithmetic means, not matched-work effects or predicted production savings.
All complete-program words and physical layouts are retained privately for
joining categories; hash values and runtime addresses are not correctness keys.

| Diagnostic measurement, ms/frame | Original GPU route | Broad native CPU |
|---|---:|---:|
| All observed complete draw bodies | 128.022 | 178.744 |
| Admission, nested within draws | 75.380 | 0.000 |
| Complete CPU lowering, nested within draws | 26.950 | 151.740 |
| Selected-category uploads, nested within draws | 4.995 | 9.297 |

Do not add nested rows. The CPU row includes constants, input gathering, native
execution, clip/texture conversion, packing and output/index materialization;
it does not isolate the generated kernel alone. Input-byte counters are not
measured GPU-transfer bytes.

Later independent max-buffer PC captures contain five complete control renderer
scopes and four native scopes. Mean complete renderer time is195.717 versus
243.322ms. CPU fallback scopes are27.747 versus151.173ms; all draw-buffer uploads
are25.684 versus31.272ms. These separate inclusive measurements are not added,
and their windows are not joined to the earlier diagnostic frame numbers.

## Where native execution helps, and where it loses

Historical IDs below identify full descriptor matches only; these are current260
timings. Five category/frame populations differ overall, including G2/G3, so
their differences are descriptive, not paired attribution.

| Exact category | Complete draw ms/frame, original / native | Decision from this trial |
|---|---:|---|
| G18, ten16-vertex draws | 9.536 / 2.293 | Confirms prior native-route opportunity |
| G11, eight draws already taking CPU fallback | 11.004 / 7.016 | Removing unsuccessful proof is worth qualifying |
| G2, accepted triangle strips | 14.355 / 25.357 | Retain GPU; complete native execution costs more |
| G3, mostly accepted triangle strips | 13.972 / 28.513 | Retain GPU; complete native execution costs more |
| G17, accepted triangle lists | 9.316 / 18.996 | Retain GPU |
| G12, accepted triangle lists | 9.051 / 16.913 | Retain GPU |
| G19, whole category including small and large draws | 8.188 / 11.083 | No whole-category CPU policy from a favorable size tail |

G11 spends4.108ms/frame in proof even though its GPU lookup count is zero and
it subsequently executes the CPU lowerer. This is a separate opportunity from
accepted geometry: avoid repeated unsuccessful proof without moving additional
vertex arithmetic onto the CPU. Neither G11 nor G18 is production-qualified by
this performance census. Only one observed incoming-state population is sampled.

Raw complete-call FPSCR change counters are16/control and240/native; errno change
counters are zero. The bounded raw samples remain available. Do not extend the
proof-only NZCV exception or infer parity from a successful draw or matching
errno. No qualification matrix was run in260.

## Copies: source-established next implementation surface

An independent audit checks the exact selected VitaGL archive,67 source hashes,
30 compiler commands and177 unchanged evidence inputs. Complete CPU output first
materializes `116 * vertex_count` bytes into a FrameList arena. BufferData then
copies that vertex payload again into driver-owned scratch; indices likewise
have separate CPU and driver copies. The selected path does not additionally
upload the whole frame arena. Actual260 memory types are not established from
allocation observations, so this is not a claimed CDRAM-byte measurement.

A bounded external output-span emitter can remove the intermediate vertex-arena
materialization. The existing lowerer can emit its batch outputs to fresh public
VitaGL storage obtained using null-data STREAM_DRAW BufferData plus map/unmap.
The public `vglAllocFromScratch`/`vglBufferData` route is also feasible, with
explicit VBO initialization, size/extent, alignment and lifetime contracts.
Neither requires an application GXM wrapper or a driver rebuild. Merely copying
the finished arena into scratch adds another staging step and is not this change.

The audit recommends preserving existing batch arithmetic and ordinary index
uploads in a first implementation, with canary/byte-equality, multiple-batch,
nonzero-first, delayed-read and failure-cleanup tests. Direct kernel output into
GPU-mapped typed storage is a separate later change: object lifetime, alignment
and uncached read/modify/write costs must be checked. No time saving follows
from source-level copy counts alone. Exact source, disassembly and previous
upload-trial distinctions are in `experiment260/agent-transfer/REPORT.md`.

## Artifacts, limitations and closure

Desktop folders `JSRF-Razor-GLES2-all-control-v260-20261014` and
`JSRF-Razor-GLES2-all-native-v260-20261014` under `jsrf-razor` retain their own
PC/PFT traces, matching ELF/SELF, raw counters, reports, sources and frame1329
probes. PFT has417/396 named records, one warning and18 native loader errors in
each run; do not use its hierarchy as clean performance evidence. Dynamic group
marker names are corrupted in PC export and are not decoded or joined to program
groups. Static complete renderer/draw labels and independent raw N260 counters
provide the stated measurements. Automated export does not prove GUI replay.

Both probes visibly show the city/title menu. They differ in168,574/307,200 pixels
(54.87%);106,728 pixels have a channel difference above2. Inputs are not proved
identical between independent runs, so this neither qualifies image equivalence
nor isolates a route bug. The images and raw comparison remain available.

Both configured runs complete, leave no application, and restore device options
with matching readback. Saved serving-root HUD/mode state is independently
compared after both runs. Both max-buffer CPU captures acquire/export successfully
per run. The Razor breakpoint ends each monitor with-1; guest exit status is
unobserved. No new GPU trace is acquired; existing GPU traces/workflows remain.

Frozen SELF SHA256:
`17bf75983b599fdcfb4b4c99c9c9b87d8cb30623eaf3b49ae858bd2ad29681a6`.

Frozen ELF SHA256:
`80a496e8678499910f68dbeef731b153ea5fc0cc1a03b8e95d6d2bac5fde3c85`.

The immutable raw identity mistakenly inherits258's human-readable mode1 text
about G18. `identity-clarification260.json` explicitly records the error and actual
broad route, pinned to both hashes; frozen source and actual routed/admission/CPU
counts are authoritative. The original identity/manifest are preserved rather
than silently rewritten.

The [whole investigation](2026-10-14-m16-admission-investigation.md) now has actual
costs for the existing complete CPU alternative, not only gross admission costs.
The next actions are to qualify the evidenced direct-fallback categories and
implement the bounded output sink, while retaining GPU execution for larger
geometry and attacking its repeated input/proof work. Stable60FPS is not achieved.
