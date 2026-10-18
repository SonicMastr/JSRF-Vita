# Measuring frame rates on the PS Vita devkit (2026-10-17)

How every device FPS comparison in M16 and M17 is taken, and why.

## Rules

1. **Reboot first.** After a run on a cold shader cache, or a crashed run (for example "Vita allocation failed"),
   the devkit stays about 6% slower for every later run of every build until `psp2ctrl reboot`. On 2026-10-17 an
   unchanged build measured 32.28 fps before a reboot and 34.23 after it; a whole "regression" bisection had been
   chasing that device state. After a reboot, run `psp2ctrl connect` until `psp2ctrl ls ux0:data/jsrf` answers:
   TMAPI-based harnesses fail with `TMAPI_COMMS_ERR_NO_CONNECT` until then.
2. **Interleave.** Compare builds A-B-A-B (M17-D17 asks for three runs of each) in one session, with the production
   build as the control, rather than against numbers from another session. M18-D0 asks for at least five pairs and
   decides on the paired differences.
3. **Windows by frame.** FPS is the median of the host's 30-frame `frame N: X fps` lines inside a frame window of the
   route (`tests/integration/inputs/fast_route213.txt`): intro 121-1111, heavy scene 1171-1441, garage 1531-1621,
   gameplay 1681-2941. With logic catch-up on (`--catch-up` above 1, the Vita default outside `--deterministic`,
   spec M16-D12) frame numbers no longer match scene time, so timing runs pass `--catch-up 1`.
4. **No probes or hashes in timing runs.** A probe written to `ux0:` costs about 9 s (a harness writing frame 1329
   to `ux0:` shows "render: execute took 9.4 s at frame 1329", inside the heavy-scene window). Deterministic probe
   runs write to `host0:` only and are never timed.
5. **Same memory mode.** Record the memory mode (DevKit Size or Console Size, `bootparam:/memory_size_switch`; the
   boot's free user RAM line tells them apart: about 449 MB free before the guest block in DevKit Size) and compare
   only runs in the same mode.
6. **Razor CPU captures** taken over different frame windows are not comparable; start captures from the run's start
   so the window lands on the same frames.
7. **Shader cache.** Every timing run must log zero `shader cache: miss` lines (a cold compile stalls the render thread
   for seconds to minutes and leaves the devkit in the slow state of rule 1).
