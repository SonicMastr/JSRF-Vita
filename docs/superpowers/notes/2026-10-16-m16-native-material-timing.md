# Native material preparation: first matched Vita timing

Candidate388 replaces the complete 0x00041BF0 entry and fuses18 resource-query
seams and5 native-helper seams. All364 qualification fixtures pass on the Vita,
including40 external callsites and full FPSCR comparisons. Mutable guest data,
callback order and dispatch-slot ownership checks remain. This fixture coverage
does not establish correctness for every gameplay input.

The matched timing builds retain attachment369, all33 additional383 profiling
scopes and the same linked candidate code. Only the boot enable selection
differs. Both omit the same previously qualified startup test fixtures. Both
use the same warm snapshot, fast-route213 and maximum-buffer1000ms CPU capture.
Runtime logs verify installed=1 for candidate and0 for control. Each capture
contains14 complete frames and130 complete81860 calls.

| Scheduled CPU allocation | Control ms/frame | Candidate ms/frame | Change |
|---|---:|---:|---:|
| Whole game-thread frame |49.755489|49.250366|-1.015%|
| 81860 outside draw union |9.944642|9.886958|-0.580%|
| 41BF0 outside draw union |4.066278|4.019379|-1.153%|

41BF0 has11.142857 calls/frame in both windows. Its outside-draw cost changes
from364.922 to360.714 microseconds/call. These are inclusive descendant costs,
not the exclusive lookup/adapter budget. Subtraction uses same-thread,
scheduler-contained interval unions; nested groups must not be added.

This is one valid pair, not a repeatability or significance result. Other scopes
vary too. Profiling overhead is shared and has not been separately measured.
No production FPS gain or title/garage scene identity is established. Retain
the candidate and inspect remaining descendant work before choosing the next
rewrite; a small first result is not a reason to discard it.

The candidate completed with91469 GPU draws and zero CPU vertex fallbacks;
control completed with91625 and zero. Both restored configuration/HUD with
readback and ended with no game application running. Native PC samples confirm
the candidate body executed; aggregate PC shares are not CPU-duration measures.

Raw traces, matching symbols, checksums and per-frame allocation are retained in
Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-material388-candidate-first-20261016
and the corresponding control-first-20261016 folder. The private
material-timing388-v1/comparison-v1/main-matched-first report revalidates both
closures and recomputes allocation from the read-only trace databases.

Candidate SELF: b069198b16e59231a19a1bcf35921f84e81b5d6f3e996bc82301a254a199a662.
Control SELF: fdac8b47fbdb3ef3cf83f5e01b94aa25da40c624723a3749cb635d3fc1431614.

## Reverse-order repeat

The identical control and candidate images were run again, control first.
Both captures contain15 complete frames and140 complete81860 calls. Material
outside-draw CPU changes4.056586 ->4.023032ms/frame (-0.827%), with11.2 calls/frame
in both windows. The local reduction has the same direction in both pairs,
approximately0.8-1.2%, but four windows do not establish statistical significance.

Whole scheduled game-thread CPU changes49.247889 ->49.337009ms/frame (+0.181%)
in the repeat, versus-1.015% in the first pair. Therefore no consistent whole
game-thread gain is established. Keep the candidate and investigate its
descendant costs; do not discard it because the local gain is below5%.

Control repeat completes90531 GPU draws and candidate90711, both with zero CPU
vertex fallbacks and verified settings/ownership restoration. The repeat trace
folders use control-repeat-20261016 and candidate-repeat-20261016. The private
comparison-v1/main-matched-repeat report retains the full allocation and FPS
samples. These remain instrumented route windows without title/garage identity.

## Remaining preparation work

The first-pair strict descendant audit partitions the candidate's4.019379ms
outside-draw material CPU into2.325580ms before the first draw,1.580930ms between
draws and0.112869ms afterward. The156 material calls contain468 complete draws;
there are312 inter-draw gaps. Control has the same draw-count histogram.

All11 existing strict descendant marker types fall inside draw submission.
Their outside-draw union is zero because those markers do not cover preparation,
not because preparation callees are free. The residual includes both caller and
unmarked callees. HitCount exports contain only Address/HitCount, so process-wide
PC totals cannot be joined to these timed intervals or assigned to this parent.

Source connects repeated matrix-constant preparation14DB70, matrix snapshot and
transpose154360/154250, property/color150D90, texture lookup14FDE0, deferred
state150170 and optional submission47B10 to inspectable call paths. Current
traces do not establish which dominates. A grouped-entry diagnostic is planned
before selecting the next native family. Matrix root reloads and ordered stores
must not be replaced by memcpy or pointer-only caching: output/root/stack aliases
and callbacks can make their ordering observable.

The private comparison-v1/descendant-union-first-v2 report retains interval
partitions, schema evidence, source connections and default interface identities.

## Family399 actual diagnostic

The seven-entry diagnostic completed in JSRF with90173 GPU draws, zero CPU
fallbacks, settings restoration and shell-only cleanup. Its1073.518ms CPU capture
contains14 complete frames and168 selected material calls. Scheduler-contained
measurements below are diagnostic costs, including added marker overhead:

| Family | Calls/frame | Outside draw ms/frame |
|---|---:|---:|
| Vertex constant dispatcher14DB70 |315|3.844592|
| Matrix snapshot154360, nested |195|1.871322|
| Matrix transpose154250, nested |207|0.471701|
| Property query150D90 |24|0.526705|
| Texture binding14FDE0 |72|0.226746|
| Deferred texture state150170 |45|0.121683|
| Optional submission47B10 |12|0.808575|

Inclusive family costs overlap and must not be added. Material time reconciles
as15.460781 = draw union5.902319 + family union outside draw5.415687 + remaining
residual4.142775ms/frame. Outside-draw time is substantially above the previous
roughly4ms measurement with fewer markers. This prevents treating3.844592ms as
a recoverable production cost or assuming ranking is independent of call count.

The repeated constant-preparation path is the next native candidate: investigate
and preserve selector dispatch, ordered matrix snapshot/transpose, dynamic root
reloads, aliases, stack residue and upload callbacks. Validate its gain using
the original lower-overhead timing configuration, not this diagnostic.

Evidence: Desktop/jsrf-razor/
JSRF-Razor-GLES2-gpu-only-material-families399-candidate-first-20261016,
material-families399.json/md and closure-verified.json, with the matching ELF and CPU
capture. Scene identity remains unestablished; no FPS improvement is claimed.

## Matrix preparation400: ARM correctness qualification

The native candidate combines the ordered154360 matrix snapshot and154250
transpose at the14DB70 callsite returning to14DBEB. It preserves root reloads,
aliases, guest stack residue and dynamic replacement ownership; the1905F0
upload remains unchanged.

On the devkit, all110 synthetic comparisons passed, including75 fused snapshots,
143 removed translated entries and15 external return PCs. Comparisons cover
full CPU state, guest memory, events, ARM FPSCR and errno. JSRF subsequently
completed the30-second interval. Configuration/HUD restoration, configuration
readback and shell-only cleanup passed. These results establish the tested
semantics; GPU draw counts and rendering qualification are unavailable for this
run, and no performance improvement is established.

The first attempt failed after the oracle because its runtime package omitted
required symbol tables. The successful retry uses the same SELF/ELF with all
five tables included; original failure evidence remains preserved. Candidate
kernel SHA256: b76ed16c45c711d366bf6beff703d73aad9a841a416768e0a3caf19a4b9f554b.

Evidence: Desktop/jsrf-razor/
JSRF-Razor-GLES2-gpu-only-vertex-prep400-symbol-retry-whole-20261016.
SELF SHA256:8450ce0945af829051eea458e3ad722d22df05ef9bfb2f034b5b1a5483dac279;
ELF SHA256:b97b79edeee5eaeb8f00fbb9d508d1dca4eda524f29352cce4d3bc1555fee457.
The next comparison must use identical surrounding sources and the original33
timing scopes, without the preboot oracle, on both sides.
