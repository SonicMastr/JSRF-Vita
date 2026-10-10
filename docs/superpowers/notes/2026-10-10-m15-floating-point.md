# M15: Vita floating-point control and invalid results

The first heap-only mismatch is frame 2,161, tick 2,302. Windows and Linux
match all 3,597 reference frames and their frame-2,161 dumps match each other.
The Vita dump has the same region layout and 38 differing dwords:

| Guest address / count | PC bits | Vita bits |
|---|---|---|
| `0x0420001C` | `0x800030A6` | `0x80000000` |
| `0x0420003C` | `0x000038EE` | `0x00000000` |
| 36 words in `0x05D32540..0x05D3B038` | `0xFFC00000` | `0x7FC00000` |

An own-code device probe reads FPSCR as `0x03000000` both at main entry and
inside a fresh SDL thread. VFP multiplies the smallest normal by 0.5 to zero
and the negative denormal `0x800030A6` by 1 to negative zero. Clearing FPSCR
DN/FZ and round mode restores `0x00400000` and `0x800030A6`, respectively.
Zero times infinity, zero divided by zero and square root of -1 still produce
the positive default NaN on ARM, whereas the PC produces negative FP indefinite.

The [Cortex-A9 FPU TRM](https://documentation-service.arm.com/static/5f037bddcafe527e86f5c293),
FPSCR register description, assigns DN/FZ to bits 25/24 and rounding mode to 23:22.
Native installation and each guest thread's first CPU initialization clear
these bits, retaining status flags. This is per-thread state: initializing
only main would leave SDL-created guest threads flushing denormals.

The scalar Float4 operations and translated SSE arithmetic use common helpers
for add, subtract, multiply, divide and square root. Their non-x86 path keeps
ordinary results, quiets and preserves the first NaN operand (then the second),
or produces `0xFFC00000` for a newly invalid result. These are the SSE masked
rules in Intel SDM volume 1, sections 4.8.3.7 and 11.5.2, also described by the
[Intel floating-point reference](https://www.intel.com/content/www/us/en/developer/articles/technical/floating-point-reference-sheet-for-intel-architecture.html).
The PC paths retain their existing hardware arithmetic without adding result
classification. The explicit ARMv7 NEON backend remains a compile check;
clearing FPSCR does not make NEON preserve denormals, so it stays disabled for
the native Vita build.

The device probe uses the actual runtime setup and scalar helpers after the fix:
both main and SDL threads preserve those denormal results and produce the PC's
invalid-result bits. Desktop tests cover operand payload/sign priority, signed
zero and denormals, and a translated dot-product fixture checks invalid and
denormal results through guest memory. The corrected device frame-2,161 dump
matches the PC byte for byte: globals, game object, heap and region map all
have identical SHA-256 hashes. The run matches the first 2,553 frames, then
reports another heap mismatch at frame 2,554, tick 2,814. A fresh run is dumping
that frame to isolate the next difference. At the unchanged measured clocks (ARM 333,
bus 222, GPU 111 and crossbar 111 MHz), that null-renderer window is 2.37 fps.

GCC/Clang portable suites, the FMA variant and ARMv7 compile check pass;
AArch64 is skipped because its compiler is absent. Both Windows presets pass
the targeted Float4, translated-fixture and native suites (46 cases, 20,175
assertions each). The translated Vita build is warning-free. The strongest
reviewer's NEON result-sign finding was fixed with lane normalization only
when the vector result contains NaNs; its static fix-round review is clear.
An additional device build forcing the ARMv7 NEON backend confirms its
invalid-result lanes produce `0xFFC00000` in main and a fresh SDL thread.
The same probe confirms NEON continues to flush denormals with FPSCR.FZ
clear, supporting the scalar VFP choice for the native Vita build.

## The frame-2,554 x87 result

Fresh Windows, GCC and Clang dumps agree at frame 2,554. The Vita differs in
one dword only: `0x05C92DA4` is PC `0xFFC00000`, Vita `0x7FC00000`.
A temporary Linux link-only write observer records the store at guest
`0x000464AE` in `FUN_00046340`, through `x87_store_f32`. Its three source
components on the guest stack are already negative indefinite. The earlier
normalizer `FUN_00044C40` squares and sums the vector, calls sqrt, divides
the float constant at `0x001C4578` (verified `0x3F800000`) by the length at
`0x00044C6C`, then multiplies each original component at `0x00044C77`,
`0x00044C7D` and `0x00044C83`. A zero vector therefore creates infinity
times zero. The observer's full run still matches all PC reference frames;
its link flags and normal executable were restored afterward.

Translated x87 add/subtract/multiply/divide and square root now correct a
newly invalid result on numeric operands to double negative indefinite
`0xFFF8000000000000`. Existing operand NaNs keep their hardware result;
arbitrary x87 payload-selection differences remain outside this correction.
The PC arithmetic paths are unchanged. The modeled ARM-result regression
fails before correction; afterward 38 translated C++ cases/138 assertions
and 26 translator tests pass. The strongest review also compares 721 decoded
instruction forms for operand order, single evaluation and pop sequencing.

An actual device probe in both main and a fresh SDL thread observes raw VFP
zero-times-infinity as `0x7FF8000000000000`, and the runtime helper produces
`0xFFF8000000000000`, with both default and prepared FPSCR. The translated
Vita build is warning-free. The fresh `native-x87-fixed` device run exits 0
after 3,597 frames over 60 virtual seconds. Every frame/tick and all three
region hashes match the PC no-overrides reference. All four frame-2,554 dump
files, including the map, are byte-identical to the PC. This establishes
parity for this deterministic null-renderer route, not arbitrary gameplay
or renderer correctness. It takes about 1,216 wall seconds with hashing.
Both Windows presets pass the updated targeted suites (47 cases, 20,179
assertions each); the portable GCC/Clang/FMA and ARMv7 checks pass, with the
unavailable AArch64 compiler skipped.
The updated Windows x86 real-game integrations also pass: recompiled
514.75 seconds, native 186.58 seconds. These are targeted integrations;
the final whole-milestone suites remain separate checks.

## Default-override normalization at frame 2,161

The Console Size cold GLES2 comparison matches the first 2,160 frames, then
differs in 36 heap dwords at tick 2,302. A fresh null-renderer dump reproduces
the same differences: the PC stores `0xFFC00000`, the Vita `0x7FC00000` at
the vectors beginning `0x05D32540` and `0x05D3AD60`. All other dumped bytes
and the region map match. A new PC default-override run matches its saved
3,597-frame reference, excluding a stale reference as the cause.

A private Linux link observer, with unchanged arguments/results and a full
successful default-reference comparison, observes `math::normalize` creating
negative indefinite from three `0x80000000` components on the guest stack.
Ghidra `0x0014C410` confirms squares/sums in scalar SSE, `RSQRTSS` at
`0x0014C43E`, then `MULSS` at `0x0014C442`, `446` and `44A`. The decompiled
normalizer used raw scalar C++ multiplication, bypassing the M15-D13 helpers.

The three normalizers now use the shared SSE multiply helper; their squared
length and square root also retain SSE operand/result rules. The existing
hardware path on x86 remains in those helpers. A regression checks both
signs of zero, every output lane, the returned length and the result global.
An actual Vita probe compiling the production vector source fails all
24 combinations before correction and passes afterward, in main and a fresh
SDL thread with both default and prepared FPSCR; the corrected probe exits 0.
Both Windows math suites pass 22 cases and 231 assertions. A fresh Windows
default run matches all 3,597 saved default-reference frames. GCC and Clang
each pass 1,235 cases and 298,565 assertions plus the no-override reference
comparison. The portable GCC/Clang/FMA and ARMv7 check passes; AArch64 is
skipped because its compiler is absent. Full default device parity is being
rerun before claiming this divergence resolved.

The post-normalizer device run still has the same 36 differences at frame
2,161. The earlier vector observer therefore identified a real normalization
defect without establishing the writer of these particular heap bytes.
A hardware GDB watchpoint at guest `0x05D32540` now captures its first
negative-indefinite write inside `math::make_segment`, called through the
native override. The generated-store hook did not observe this host write.

Ghidra `0x0014B910` confirms `end - start`, scalar squared length, RSQRTSS
at `0x0014B981`, and MULSS at `0x0014B985..98D`. `make_ray` at `0x0014C1C0`
repeats that sequence without storing the end. Both now use SSE subtraction
and the shared corrected normalizer. A coincident-endpoint regression checks
direction bits, unchanged start/end bytes and both untouched record words.
The production geometry source on Vita fails all 16 signed-zero/main/SDL/
default/prepared combinations before the fix and passes them afterward.
Both Windows math/geometry suites pass 31 cases and 349 assertions. GCC and
Clang each pass 1,236 cases and 298,597 assertions, plus all 3,597 default
reference frames. Portable GCC/Clang/FMA and ARMv7 checks pass; AArch64 is
unavailable. A fresh production GLES2/protected-probe comparison is running;
these targeted results do not establish full default device parity yet.
