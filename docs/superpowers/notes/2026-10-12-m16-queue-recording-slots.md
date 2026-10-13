# Bounded frame recording allowances

Actual JSRF CPU86 adds private bounded call scopes around frame acquisition,
enqueue, dequeue, recycling, Swap, vblank waits and the host event pump. Queue
scope endpoints remain outside its leaf mutex. The renderer stays on core1
and the private exception-safe admission workers on cores0/2. The source-built
installed-equivalent vitaGL archive, corrected public arena append, shader
cache and numeric/domain/pacing policies match CPU84; scratch memory is off.

The native PC export is clean: 298,681 samples over 595.691 ms and 1,254 named
functions, with 73,239 module-only samples. Frame2401 reports 3.73 FPS. Two
exported complete frame-acquisition scopes average 121.713 ms. Between two
complete renderer scopes, a 135.457 ms gap includes 117.029 ms of same-owner
dequeue scopes and 0.886 ms of event-pump scopes. One acquisition runs from
172.893 to 300.795 ms; recycling ends at 300.776 ms. These observed intervals
identify serialization, not exclusive CPU cost or full-route scene latency.
Vblank scopes belong to multiple guest threads and must not be summed as the
render producer's cost. The private analysis retains their owner identities.

`FrameQueue::recycle_locked` retains one cleared spare, choosing the larger
arena. Before this fix, returning a second owner while that spare was ready
discarded one arena without returning its recording allowance. Repeated
bursts therefore permanently reduced the number of usable owners, eventually
forcing recording and execution to alternate. Returning exactly one fresh
allowance when a spare is discarded restores the configured owner budget.
The queue capacity, protected-frame behavior, largest-arena reuse and initial
three-recording limit are unchanged. This does not retain an additional pool.

The new completed-burst regression fails on the original code: its second
acquisition stays blocked despite two returned owners. The corrected code
allows both acquisitions, then still blocks the next until the final active
owner returns. All 16 frame-queue cases / 134 assertions pass. The ordinary
Razor-OFF Vita build is warning-free; the private markers are not in public
source. A target-name mistake in the first test build is retained separately;
the actual test failure is from the successfully built original queue.

CPU86 retains its own raw trace, SELF/ELF, source, baseline archive, cache,
native reports and hashes under Desktop/jsrf-razor. Its 210-second request
finishes, the app is absent and configuration restoration passes exact
readback. The deliberate Razor breakpoint monitor exit -1 is independently
recovered. The first private pack failed because its 4,544-byte metadata gap
was smaller than the required 4,728 bytes; the capture-only .init_array address
0x81a53000 leaves 8,640 bytes. Production link policy is unchanged.

CPU87 runs the repaired accounting with the same private phase scopes,
exception-safe workers and baseline vitaGL. Its clean export records 499,026
samples over 785.329 ms, resolves 1,371 functions and retains 133,336
module-only samples. The frame2401 reading is 4.79 FPS, 28.418% above CPU86's
3.73. The captures have different durations and unqualified scene identity;
this is exploratory normal-route evidence, not a protected-scene guarantee.

| Observation | Original CPU86 | Repaired CPU87 |
|---|---:|---:|
| Complete acquisition scopes | 2 | 4 |
| Mean acquisition wall, ms | 121.713 | 36.694 |
| Complete dequeue scopes | 10 | 3 |
| Mean dequeue wall, ms | 23.467 | 0.008 |
| Complete renderer scopes | 2 | 3 |
| Mean renderer wall, ms | 162.769 | 200.422 |

CPU87's two observed between-execution gaps are 12.834 and 24.777 ms, with
only 0.006 and 0.008 ms in dequeue scopes. The renderer is no longer spending
117 ms waiting for the producer in the sampled gap. Its own execution and
admission scopes grow while producer work overlaps them: prepasses average
81.961 ms versus 40.853 ms. Do not add nested scopes or infer exclusive costs.
The next scheduling investigation should measure producer/worker contention,
including the migrating producer's residence on the renderer's core.

The matched allocated ELF changes only .text (+4 bytes); .data/.bss and
other allocated sections are unchanged. The guest arena reports the same
101,654,528-byte reserved / 94,023,680-byte committed peak on CPU86/87. These
guest totals do not qualify host-heap or CDRAM peaks. CPU87 completes the
210-second request, leaves the app absent and restores configuration exactly.
Own evidence and queue-recording-slots-cpu86-v87-comparison.json are indexed
on Desktop/jsrf-razor.

Audio-active GPU88 captures display frame2460 with the same repaired queue,
private workers and baseline vitaGL. Its 27,400,412-byte SGX loads in Razor's
native model with zero data errors or warnings. SQLite export for this model
is unsupported; that diagnostic is retained separately. GUI replay and pixel
correctness are unverified. The run completes its 210-second request, leaves
the application absent and restores configuration and its private HUD settings.
Its own SELF/ELF, raw capture, source, archive, cache and hashes are adjacent.

Current-JSRF-Captures.md directly links CPU87/GPU88 and matching symbols.
The final source check strips only the private queue scopes and verifies that
both capture builds' queue body equals the committed public implementation.
Stable 60 FPS, scene identity, production memory, image/hash/audio and a clean
timed PFT function timeline remain open.
