# Actual JSRF caller and worker priority diagnostics

The [caller priority follow-up](2026-10-13-m16-scoped-fallback-priority.md)
passes local checks but actual CPU112 exits with monitor code3 before its
capture. A separate diagnostic build labels fatal branches, records priority
expectations/readbacks and keeps the original guard, numeric and scheduling
decisions. The exact original exit remains unresolved; no fix is claimed.

## Identical executable repeats

CPU114 captures earlier, at frame2161. CPU116 reuses exactly the same SELF/ELF
and captures at the original frame2401 window. No rebuild separates those two
runs. Both reach run-for without a named guard diagnostic, leave the app
absent and restore configuration exactly. Their monitor breakpoint exits are
recovered from final game logs; guest exit code is not independently observed.
Neither successful repeat explains or invalidates CPU112's earlier failure.

CPU114 records395,056 PC samples and1,301 resolved functions over613.36ms.
Two complete frames take188.16/195.25ms, each containing593draw-upload bars.
CPU116 records461,717 samples and1,403 resolved functions over664.61ms at333MHz.
Its three complete frames take131.51/221.70/181.15ms, each containing565uploads.
Complete-frame analysis excludes partial or other-owner child scopes and is
bound to the own capture database and SELF hashes. These early and late windows
are different scenes; they do not form a paired performance comparison.

All three participating threads have observed priorities159 and160 in both
captures. Fallback restores the caller's original priority and worker160 after
joining. Worker masks0/2, caller1, clock, numeric thresholds, pacing, memory
limits, scratch reclamation and original5% gate remain unchanged.

## Fallback delay and next bottleneck

CPU116's20 parallel fallback calls last at most2.82ms. Worker-start offsets
are at most0.737ms and the caller finishes within0.362ms of the last worker
marker. The earlier worker-only CPU110 had a39.20ms tail with only0.328ms of
recorded owner scheduling. These marker observations show the long fallback
tail is absent in the captured caller-and-worker trial. They do not measure
exact kernel wake latency or prove all future calls behave this way.

| CPU116 inclusive scope | Mean wall | Mean owner scheduled |
|---|---:|---:|
| Complete frame execution | 178.12ms | 119.80ms |
| Admission/setup prepass | 99.47ms | 42.33ms |
| Caller CPU vertex fallback | 0.956ms | 0.900ms |

Core0 admission worker scopes average66.27ms wall and41.66ms scheduled; core2
averages14.46/10.57ms. Their counts differ because edge frames are partial.
Prepass includes independent setup/upload. Worker and caller bars overlap and
must not be added as exclusive costs. Missing scheduling can undercount work.
Logged frame2401 FPS is5.57, versus CPU1104.59 and CPU1065.76 in separate runs;
this does not qualify sustained gameplay performance or stable60FPS.

The next bounded private trial boosts both caller and existing workers only
through joined parallel admission/setup, restoring priorities before draws or
exception unwind. Serial small frames retain original scheduling. Its control
must fail the missing-scope assertion after existing verdict/reason/source,
callback, threshold, FP-control, exception and reuse checks. Candidate checks
include priorities during the callback and after joined success/failure. This
targets measured scheduling delay without weakening numeric admission.

Ordered relative-constant block summaries were also reconsidered from retained
evidence:42,558 checks pass, but the local gain is only1.80%, below the5% gate.
The singleton-fetch and quadrant experiments also fail that gate. Those
rejected arithmetic changes are not repeated or adopted.

## GPU and retained artifacts

Separate GPU115 captures audio-active display2460 in a27,227,852-byte SGX.
It reaches run-for with monitor exit0, leaves the app absent and restores both
configuration and HUD settings. Native loading reports zero data errors or
warnings; SQLite GPU export is unsupported separately. GUI replay and pixels
remain unverified. Its actual candidate and renderer sources match CPU114/116,
and each raw capture retains its own exact SELF/ELF.

Desktop `jsrf-razor/Diagnostic-Fallback-JSRF-Captures.md` links the late CPU116,
early CPU114, GPU115 and preserved failed112 evidence. Manifests verify388,
389 and619 files for CPU114, CPU116 and GPU115 respectively, with251 files for
failed112. Sources, vitaGL archive, link map, shader cache and analysis tools
are retained privately. Existing preferred, scanner, overlap and earlier
fallback pointers remain available. Production scenes, images, correctness
hashes, audio reference, memory and sustained frame-time gates remain open.
