# Native stereo nibble decoder

The candidate at `0x00144F60` replaces the translated integer predictor with
ordinary C++ in `game/src/media/nibble_decoder.cpp`. The original executes
199 instructions in 684 bytes; its deployed translated body is 1,292 ARM bytes,
compared with 550 for this native body. This is a working-branch candidate;
production, audio/state and sustained performance qualification remain open.

## Contract and correctness

The function uses cdecl, eight stack dwords and a plain RET. It returns the
original EAX count bits. Two 18-byte channel blocks produce 32 signed PCM16
samples per channel. Signed low-word coefficients, low-dword wrapping, arithmetic
right shifts and saturation retain the original order. The live nibble table at
`0x001E0918` is read after high-sample writes. The original's encoded-byte latches,
output-store order, early marker behavior and final history-store order are
preserved under buffer aliases and unaligned accesses. Marker exits keep prior
PCM writes without flushing histories. The alternate decoder at `0x00145210`
is unchanged. Both PCM outputs and both four-byte histories have an A/B footprint.

The original also reuses a caller argument slot for its predictor. The native
adapter copies arguments to its host call frame; the real caller discards the
arguments. Aliases into the original's temporary/caller argument stack are
outside the portable row contract, under M13/M14's existing stack-residue policy.

Independent original/oracle checks cover counts, coefficients, markers,
unaligned buffers, wrapping, saturation and aliases. Public behavioral tests
have 13 cases / 85,895 assertions; footprint tests have 3 cases / 67 assertions.
Actual Windows JSRF reaches 1,423 every-call A/B comparisons, exits zero and
matches the pristine deterministic hash log. Portable GCC/Clang tests and ARM
compilation pass without warnings.

## Vita probe

The first private control probe faults because its timed loop reuses arguments
that the original overwrites. The corrected probe rebuilds the eight arguments
and return slot before every original, control and native call, identically
inside each timed path. It passes 2,282 comparisons across both FZ modes,
2,552 full FP/errno checks and output/history canaries. Host sanitizers pass;
the omitted-refresh negative control reproduces the earlier fault.

At the unchanged readback clock of 333 MHz and core 1, paired warm timings total
1,831,706 us original, 300,791 us native and 1,827,367 us identical-original
control: **83.58% lower isolated decoder cost**. The native passes the existing
5% gate; the identical-original control is correctly rejected. Argument refresh,
placement checks, FP controls and the 40-second budget are unchanged. Neither
probe establishes a whole-game FPS gain.

## Actual JSRF CPU129/GPU130

These separate VitaGL/GLES2 runs retain the original CPU125/GPU126 control
renderer. Mapped fallback output, indirect dispatch and constant-query trials
are absent. Both own frozen executables have 316 shared overrides.

CPU129 records 382,414 samples and 1,335 named functions. The native decoder and
adapter account for 1,163 direct PC samples (0.3041%), compared with 2,220
(0.5467%) in CPU125's translation. Three complete render scopes average
172.451 ms versus 179.555 ms; the logged frame-2401 rates are 5.67 versus
5.72 FPS. These are short, unpaired windows, with shared helper cost and
scheduling differences. They establish native execution, not causal or sustained
FPS improvement. The run-for marker, application absence and exact configuration
restoration are verified; the CPU breakpoint-monitor exit is recovered and the
guest exit code is unobserved.

GPU130 retains 27,277,688 SGX bytes at display 2460. Its native loader reports
zero data errors or warnings. The console records `run-for elapsed` and title
unload; the saved device log stops at 35.8 seconds, even after a second fetch.
The original completion record's `RunForElapsed=false` is preserved and this
console/file discrepancy is explicit in qualification. Application absence,
configuration readback and HUD restoration pass. GUI replay, pixels, protected
hash/audio behavior and production memory/performance are unverified.

Private evidence is under `Desktop/jsrf-razor`: native-nibble candidate/control
v2, the Windows native-nibble-hybrid-v3 check, and CPU129/GPU130. Each actual-game
package retains its own SELF, ELF, source, linked vitaGL archive, shader cache,
loader/analysis logs and verified artifact hashes. The desktop index is the raw
capture availability authority.
