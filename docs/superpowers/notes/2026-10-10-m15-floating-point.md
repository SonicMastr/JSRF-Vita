# M15: Vita floating-point control and SSE invalid results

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
