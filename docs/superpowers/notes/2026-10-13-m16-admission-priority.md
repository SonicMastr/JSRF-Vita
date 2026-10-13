# Scoped admission priority in actual JSRF

The private caller-and-worker159 guard now covers joined admission/setup, then restores original caller and worker160 before draws or unwind. The renderer, numeric/domain gates, clocks, memory and five-percent local threshold remain unchanged. This is an experiment, not a default.

## Local checks

RED passes46 verdict/reason/source and13 overlap/exception/control/reuse checks before failing the missing-priority assertion. GREEN passes those plus3 scope success/setup-exception/owner-exception/reuse checks with exact priority restoration. Qualified local totals879911/330716us are62.41% lower against independent serial admission. They measure combined parallel admission, not the isolated priority boost.

## Actual CPU117

The own-symbol PC capture retains421491 samples and1351 resolved functions at333MHz,691.764ms. Its three complete render scopes take107.702/108.924/107.654ms, each565 draw uploads. Mean prepass is31.424ms, passes67.127ms. The previous diagnostic116 has178.118ms mean render/99.473ms prepass in a separate, unpaired window.

Both admission workers now have approximately30.5ms wall/30.2–30.5ms scheduled time. Yet the logged frame2401 game rate is4.96FPS versus116's5.57FPS. The complete render scopes are separated by97.868/109.038ms gaps, and the dequeue wait records15 waits averaging14.451ms, with0.084ms scheduled. This supports inspecting production/queue scheduling rather than claiming rendering acceleration proves a game gain. Priority changes can redistribute time from the producer; attribution remains an inference.

The caller records159/160; worker bars record159 only during this window. The local restoration tests verify160 after joins, but absent idle160 scheduler bars are not independent proof of restoration. Normal run-for, application absence and exact configuration restoration are verified. Razor software-breakpoint monitor exit-1 is recovered; guest exit code is not independently observed.

## Actual GPU118 failure and retained frame

The matching-source GPU run captures display2460 with audio active, retaining27265336SGX bytes. Native loading logs zero errors/warnings; GPU SQLite export remains unsupported and GUI/pixels unverified.

The run then exits3 after155665ms, before normal run-for completion. Unlike the earlier112 failure, this console names the branch: worker priority expected160, actual159, followed by worker priority readback guard. The caller is159. Application absence, configuration readback and HUD restoration are verified. This identifies the failed assertion; it does not establish priority inheritance, delayed kernel updates, or the exact cause of112.

The next bounded correctness experiment restores and verifies priority on each worker before publishing completion, then retains the owner's post-join check. This changes synchronization order rather than accepting159 when160 is required. Admission remains160 while that fallback restoration is tested, because the admission boost does not establish a net game gain.

## Artifacts and limits

Desktop/jsrf-razor/Admission-Priority-JSRF-Captures.md links CPU117, GPU118 and their own SELF/ELF/source/archive/cache packages. Hashes verify386/618 files respectively and17 files in each local probe. Preferred92/93 and scanner98/99 are unchanged. Captured PC samples and user scopes are not exclusive function costs or timed PFT. No image/hash/audio/memory/full-game or stable60FPS qualification is established. CPU112's exact branch remains unknown. No candidate adoption or milestone PR is justified by these results.
