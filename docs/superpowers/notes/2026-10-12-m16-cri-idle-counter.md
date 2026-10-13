# Reclaiming the CRI idle-counter core

CPU65 and CPU66 expose the normal-mode busy loop at 0x0013B180. Its
0x0025EFA8 statistic is read only by that loop (M4b survey section9.1 and
cri_glue.h). Normal locks resume it, but NtSuspendThread cannot suspend an
already running foreign thread (M3a-R4). It therefore continues consuming
CPU after the last unlock. Deterministic mode already leaves it suspended.

The Vita native host now keeps this unused counter at its suspended start
gate in normal mode too. CriGlueServices::resume_idle_counter defaults to
true; Vita sets it false using VitaSDK's __vita__ compiler guard. Both idle
resume and suspend calls are omitted together. Preserve the shared depth,
each caller's nested depth/saved priority and the original server handshake.
No clock, pacing, numeric, worker or memory policy is changed. The unused
counter is not incremented, the same documented deviation as M4b-D6.

Private CPU67 changes only the idle resume/suspend calls relative to CPU66,
with the same fine renderer scopes, normal scheduling, snapshot and muted
360-host-second route. Own-symbol exports are clean; application absence
and exact configuration restoration pass. The captures show:

| Observation | CPU66 | CPU67 |
|---|---:|---:|
| Actual capture length | 562.129 ms | 561.025 ms |
| Idle-loop PC samples | 62,219 | 0 |
| store32 PC samples | 134,593 | 21,823 |
| Recorded game scheduling / capture length | 2.334 cores | 1.447 cores |
| Uncaptured FPS at frame2881 | 15.37 | 15.37 |
| Uncaptured FPS at frame2941 | 15.01 | 14.99 |

This reclaims about0.887 core equivalents in recorded scheduling without
establishing an FPS gain. HitCount has no per-thread PC ownership; do not
assign the remaining store samples to a particular thread. CPU67 has
267,590 samples, 35,118 unresolved samples and 1,256 named functions.
Renderer scopes still average39.103 ms. Capture overhead applies; scenes
and full production image/hash/audio gates remain unqualified.

The first new normal/audio GPU68 build used the wrong VITA compiler guard;
the request compiled out. Preserve it as an audio-enabled baseline, with
its initial identity claim corrected in qualification.json. GPU69 uses the
verified __vita__ guard; its ELF contains the dormant-counter diagnostic.
Its fresh device boot log confirms that path and active 48 kHz stereo
output. The owned 15,354,136-byte GPU69 SGX loads with zero native errors
and warnings. The application exits after the requested run; configuration
readback is exact and the HUD settings are restored. Uncaptured frame2881
and frame2941 report15.21 and15.01 FPS. GUI replay remains unverified.
Neither run is a stable60 result or an audio sample/reference qualification.

The first regression fails to compile before the service flag exists.
Fourteen CRI cases then pass, including nested/interleaved priority
restoration, default idle calls and server resume despite the dormant-counter
policy. The combined quick CRI/GLES2 suite passes44 cases/1,625 assertions.
Both normal and Razor native builds are warning-free. Razor-only GPU SCE
layout correction stays private; it does not change the production linker.
