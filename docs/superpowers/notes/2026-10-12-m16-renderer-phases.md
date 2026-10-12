# Actual JSRF renderer phase timings

Normal scheduled JSRF runs on VitaGL/GLES2, with ordinary shader, proof,
memory and pacing policies. CPU66 adds timed Razor scopes around validation,
texture work, admission, fallback, uniforms, buffer uploads, attributes,
pipeline state, submission and presentation. Each scope preserves the
original ordering, arguments and result. Production compiles the scopes out.

The clean own-SELF export has 430,123 samples over 562.129 ms, 22,371
unresolved samples and 1,236 named functions. Nine complete renderer scopes
average 39.901 ms, including 37.187 ms in passes. Within this capture:

| Scope | Complete calls | Inclusive wall total |
|---|---:|---:|
| Vertex admission | 162 | 90.80 ms |
| CPU vertex fallback | 45 | 89.07 ms |
| Opaque vertex scan | 333 | 47.49 ms |
| Draw buffer uploads | 630 | 40.92 ms |
| Draw submission | 630 | 15.00 ms |
| Frame validation | 9 | 13.33 ms |
| Fixed uniforms | 630 | 6.69 ms |
| Native uniforms | 117 | 1.10 ms |

Totals measure complete individual scopes, not exclusive CPU cost. Boundary
calls can differ between scopes. Parent/child scopes and different threads
must not be summed as exclusive work. These are user markers, not PFT
function records. Capture and marker overhead remain unqualified.

Frame windows 2821/2881/2941 are 14.93/15.37/15.01 FPS; exclude the
capture-affected 2851 window. The run completes 360 host seconds, restores
configuration exactly and leaves no application running. Its poll-scripted
scene has no protected-image qualification. Raw CPU, matching SELF/ELF,
source, reports, cache provenance and hashes are in Desktop/jsrf-razor,
package JSRF-Razor-GLES2-GPU-vertices-v66-20261012. Earlier GPU60 is separate;
no GPU trace was requested for this diagnostic-only marker run.

The next optimization targets admission and CPU fallback, with buffer and
opacity scans following. Uniform work is smaller in this capture. No stable60
or full production qualification is established.
