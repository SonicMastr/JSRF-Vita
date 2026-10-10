# M15 production timing and M16 starting profile

The `native-bounded-production-baseline` package runs through TMServer on the
connected devkit in Console Size mode. Its VPK SHA-256 is
`1e30b780d95d8662e272f7a3f2df5b542ae894ba88cbfe6a10374f97ce3608cd`;
the matching ELF is
`92b556b6a0e49568cb7ffce18971b843c17f569c7e15fdde1502300482b17f2f`.
It includes the bounded recording queue and disabled extra vitaGL display
wait, with the full 161 MiB guest block, 64 MiB newlib heap and normal stack,
worker and renderer budgets. This is opening-route coverage on a devkit;
a separate retail Vita and other levels have not been tested.

Configuration: GLES2, default 315 overrides, audio enabled, deterministic
unpaced `new_game.txt`, 60 virtual seconds and a fresh copy of the warm PC
reference userdata. The three programs load from cache. No hash calculation,
frame dump, protected probe, audio WAV dump or private observer is enabled.
Earlier measured clocks are ARM 333 / bus 222 / GPU 111 / crossbar 111 MHz;
no clock-setting command changes them for this run. ClockRun fields from
TM thread snapshots are not verified execution-time units.

The Vita reports one FPS interval per 30 actual presents. These intervals
include CPU recording, renderer work and remaining driver synchronization;
they are not GPU-exclusive times. In unpaced deterministic mode, negative
game-QPC drift compares virtual time to wall time and is not evidence of
an inaccurate normal-mode clock.

| Observed phase | Interval-ending present count | FPS |
|---|---:|---:|
| Title / New Game menu | 2,401 | 1.62 |
| Title / New Game menu | 2,431 | 1.79 |
| Corn's garage dialogue | 2,851 | 0.41 |
| Corn's garage dialogue | 2,881 | 0.47 |
| Garage, later camera/dialogue phase | 3,151 | 0.85 |

TMServer screenshots identify the New Game menu over the city and Corn's
garage dialogue. The first capture's timestamp falls in the 2,371 interval,
which is excluded. The second capture is bounded by execute-log frames
2,810..2,811 (host timestamps 2026-10-10 06:06:09.995..06:06:10.711,
America/Chicago); the corresponding 2,821 interval is excluded. Captures and
game art remain private. A final capture at execute frames 3,550..3,551 shows
the player and HUD in the garage after the dialogue; the 3,571 interval is
also excluded. Later garage camera/dialogue windows reach 0.77–0.85 FPS;
this is a different view, not an optimization comparison. The production run
renders through frame 3,597 and exits 0 by `run-for elapsed` at 2,072,114 ms.
It passes the old live frame-3,232 allocation-failure point. Guest-arena
peaks remain 100,737,024 reserved / 93,237,248 committed bytes, highest
end `0x08640000`. This run does not have a private newlib-usage observer.

The package has the earlier composed mip-tail wait-error branch. Final review
finds that a failed inner wait could be hidden by the outer successful drain;
an actual composed-wrapper regression reproduces it, and a shared first-error
recorder fixes it. The successful wait/copy ordering used in this baseline
is unchanged. The rebuilt package separately completes the null-renderer
opening route and matches all 3,597 PC reference lines exactly; its identity
and coverage are in the device-validation note. The rare failure path is
tested by the SDK shim rather than induced on the device.

The older suspended-PC garage sample is described in the device-validation
note. Across two vertex workers, 32/160 observations resolve to
`xshader::run_batch`, nine to `read_source` and twelve to worker waits.
Across five Xbox host threads, 16/400 resolve to `run_batch`, four to
`read_source` and seven to `native::run_game_row`. Sampling takes 20.631
seconds and suspends threads for 1.075 seconds total. These counts identify
CPU candidates; they do not assign exclusive cost percentages or establish
the cause of the slow GPU/backend steps.

M16 starts by measuring CPU submit/vertex/mixer work separately from GPU
completion with host-monotonic time, preserving an observer-free baseline.
The M13 route remains GPU vertex lowering, specialized combiner shaders,
NEON mixer work and profile-selected overrides. The generic combiner and
CPU vertex fallback remain correctness references. Removing alpha-test
discard, reducing uniforms or changing buffers needs measured evidence on
this driver rather than an assumed speedup.
