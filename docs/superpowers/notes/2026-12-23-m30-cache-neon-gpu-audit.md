# Caches, NEON and the GPU: what a static audit found (2026-12-23)

The user's direction: "remember we have NEON, and we can move anything that can be done on the GPU to the GPU. L1 is
64kb per core, 32 for data, 32 for instructions. And we have a shared 2MB L2 for all cores."

A read-only audit went through the port's ELF (`nm --size-sort`, the disassembly), the patched host sources, our
`jet2/port` code and the CPU capture of `2026-12-23-m29-cpu-capture-g1.md` along those three lines. Its full report is
outside the repository (`jet2.out/opt/audit/cache-neon-gpu.md`). This note keeps what decides work. Every gain below
is an estimate; nothing here was measured on the device by the audit.

## Result in one paragraph

No new certain waste on the game thread beyond what the CPU capture already lists. NEON is not where the frame is:
each loop that can be vectorised with the same bits is worth 0.1 ms or less a frame. The cache picture supports the
device-thread split (spec M30): the game thread's per-draw data fits L1 (about 10 KB) but shares it with the game's
traversal, and the code one draw runs through Jet2's device layer and our recorder is at least 22 KB of the 32 KB of
instruction cache before the game's own code. Two certain items are on the sound core and are small.

## Findings and what is done with each

| # | Finding | Evidence | Decision |
|---|---|---|---|
| 1 | The verify worker streams about 0.5 MB a frame through the shared 2 MB L2 (`Hasher::blocks`, about 4.7 ms a frame of core 2) | capture samples; 532 KB hashed a frame | Measure: one title run with the verify interval at 0 against the default, game thread ms a drawn frame. If the game thread gains, lengthen the interval for kept geometry whose every write is announced |
| 2 | One draw's code does not fit the 32 KB instruction cache: `Prepare` 13.2 KB, `Recorder::submit` 1.7 KB, `DrawKept`/`DrawPlaced` 1.5 KB each, `GxmDevice::Submit` 1.3 KB, 22.4 KB in the listed functions | static sizes | M30: the device layer runs on its own core, so the game's traversal and the device layer stop evicting each other |
| 3 | `CSysColiManager::RunQueries` (1.18 ms a frame) rejects boxes with scalar compares and moves floats through core registers | capture samples, disassembly | Take line samples first. A NEON compare is exact except on denormal inputs, so it also waits for row 10 |
| 4 | `Prepare` has about 2.5 KB of debug dumping and 1.4 KB of shader creation inlined on its hot path | byte breakdown by line | Moves with M30 to the device core. Outlining them is a small anchored edit; do it when `Prepare` is next touched |
| 5 | Colour packing in `GetMaterialPart` is scalar `rint` chains | 0.23 ms for the whole function | Not now: under 0.1 ms |
| 6 | `SampleCameraAnim` searches keys one at a time, three times a call | 0.16 ms | Not now |
| 7 | `Fetch` converts one component at a time | at most 0.1 ms | Not now |
| 8 | Uncompressed textures are unswizzled by the host and swizzled again by our renderer, although the Xbox order of a W x H texture is the SGX order of the H x W transposed one; 16-bit and 8-bit formats are widened to 32 bits | both interleave orders in the code | Scene start only (277 ms for 6.4 MB at the title). Log the formats created and time each pass before planning. A one-pass permutation is exact; native 16-bit sampling is not shown to give the same bits |
| 9 | The 1 MiB record ring is cycled end to end while a frame writes 0.1 to 0.15 MB | sizes | Try 256 KiB in a timing series (`GxmOptions::ring_bytes`, `gxm/gpu_gxm.h`; it has no run-time switch yet), keep it if nothing waits on a full ring |
| 10 | Only the mixer thread sets flush-to-zero and default NaN. What the other threads run with is not stated in the SDK reference | `audio/sound_glue.cpp` | Print FPSCR once from the game, device and render threads at start. It decides whether new NEON float code on those threads matches VFP in every case |
| 11 | The mixer decodes a voice's current ADPCM block again in every 32-sample mix block, because the block number is reset before each (`MixVoice`) | source; a 22 kHz voice decodes each block about 5.3 times | Certain and exact (keep the block while its source bytes are unchanged). About 0.7% of core 3 a mono voice. Planned after M30b is dispatched: core 3 has room today, and M30 moves more threads onto it |
| 12 | The mixer calls `pow` once a voice a mix block for the pitch | source; 1,500 calls a second a voice | Certain and exact (remember the result for the pitch register's value). With row 11 |
| 13 | Let the GPU read the Xbox vertex types (U8N, S16) instead of four floats an attribute | `programs_vita.cpp` | Idea. Saves GPU memory and bandwidth, little CPU. `NORMPACKED3` has no libgxm format, and the rounding of the normalised types is not verified. After the CPU side reaches its target |
| 14 | Across the device-thread split send the writes (state words, constant ranges), not a snapshot of the state a draw | 500 to 855 KB of constants a frame already goes to the GPU; snapshots would add 1.8 MB | This is spec M30's design (D3, D4) |
| 15 | Constants that do not change within a pass in a second uniform buffer | libgxm's default buffer is rewritten every draw | Idea, with the constant-block trim |

## What the audit could not determine

The FPSCR a new thread gets; the CPU clock during the capture; voice counts and how many are ADPCM; which texture and
vertex types the title uses; whether libgxm unpacks U8N, S16N and 16-bit texels to the bits the CPU conversion
produces; any cache miss count (every L1 and L2 statement above is a size argument); the cost of the constant copies
(`sceClibMemcpy` is not in the capture).
