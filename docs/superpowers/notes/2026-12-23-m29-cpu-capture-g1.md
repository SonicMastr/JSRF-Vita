# M29: what the game thread spends its frame on (Razor CPU capture g1, 2026-12-23)

The first CPU capture of the Jet2-based Vita port after the shader bank's rules (plan M29b) made the game thread the
limit. It answers the audit's question for the CPU side: what is blatant, what only looks reducible, and what the
remaining cost is made of. Plan `docs/superpowers/plans/2026-12-23-m29d-draw-path-waste.md` takes its certain findings.

The capture files and the line-level report (with addresses) stay outside the repository; this note holds what another
session needs.

## 1. The capture

- Port at `0f605bee`, GXM renderer, shader bank of M29b, the title's flyover, 8.0 s (log seconds 49.2 to 57.2), about
  256 drawn frames (30 to 37 fps), 5,566,331 PC samples.
- PC samples carry no thread and no call stack. **1 ms a drawn frame is about 118,000 samples.** A sample names the
  start of the straight-line run being executed, so a function's total is exact and a line's share is an estimate.
- The game runs up to two logic ticks for a drawn frame when a frame is late (Jet2's `host/device.cpp`, the skipped
  tick rule), so below 60 fps the update is paid nearly twice a frame.

| Thread | Core | Scheduled | Of the 8 s |
|---|---|---|---|
| Game thread | 0 | 7,615 ms | 95.2% (29.7 ms a drawn frame) |
| `gxm-render` | 1 | 1,413 ms | 17.7% (5.5 ms a frame) |
| `worker` (the kept geometry's verifier, `Hasher::blocks`) | 2 | 1,210 ms | 15.1% |
| Sound mixer | 3 | about 2,016 ms (from its system calls; the scheduler table does not list core 3) | about 25% |
| CRI ADX, timers, display queue, log | 2 | under 420 ms together | |

Cores 1 to 3 are mostly idle; core 0 is full.

## 2. Samples by kind

| Kind | Samples | Share | About, a drawn frame |
|---|---|---|---|
| Game code (logic and its own draw traversal) | 1,542,721 | 27.7% | 13.1 ms |
| Jet2's device layer (`host/device.cpp`, `shaders.cpp`, `textures.cpp`) | 898,852 | 16.1% | 7.6 ms |
| Audio threads (`Mix`, the effects path) | 738,514 | 13.3% | core 3 |
| Verify worker | 526,031 | 9.5% | core 2 |
| Addresses outside every listed module (inferred: kernel) | 451,315 | 8.1% | 3.8 ms over all threads |
| SceLibKernel (`memcpy` is routed there) | 439,383 | 7.9% | 3.7 ms over all threads |
| Render thread functions | 257,964 | 4.6% | 2.2 ms |
| The port's recorder and GXM device, on the game thread | 227,117 | 4.1% | 1.9 ms |
| C library, TLS helpers, software division | 224,025 | 4.0% | 1.9 ms |
| SceGxm | 184,479 | 3.3% | 1.6 ms |
| The port's device hooks | 71,985 | 1.3% | 0.6 ms |

The game thread's profile is flat: no function is over 2.5 ms a frame. The largest: `Prepare` 2.50 ms,
`CSysColiManager::RunQueries` 1.18 (update), `DrawKept` 1.10, `RunVertexProgram` 0.94 (title only: it places small
draws on the wide screen), `DrawMeshTreeAtKeys` 0.84.

A separate run with `JET2_FRAME_PHASES=1` on the same content: update 8.6 to 10.1 ms (two ticks; one is 4.5 to 5 ms),
the game's draw pass 22.1 to 24.7 ms a drawn frame.

## 3. Certain findings (plan M29d)

Each is work whose result is not used, or is made again from inputs that did not change. Every fix is exact. Together
about 1.1 to 1.3 ms a drawn frame (estimated from the samples; nothing was measured with a change applied).

| # | Finding | Where | ms a frame |
|---|---|---|---|
| C1 | `words_differ` compiles to spills and one NEON-to-core move per lane; it is the compare of every state block | `jet2/port/device/compare.h`, called from seven places of the patched `host/device.cpp` | 1.21 spent, about 0.5 saved |
| C2 | The draw distance factor is made again for every effect element and stage object, through two calls and a division | `host/window.cpp` `HostDrawDistance` | 0.15 |
| C3 | The debug switches of a draw (`JSRF_SKIP`, `JSRF_ONLY`, the dump's draw index) are evaluated for every draw | `host/device.cpp` `DrawPlaced` | 0.13 |
| C4 | The reversed depth's numbers are made from the projection matrix for every draw | `host/device.cpp` `ReverseDepth` | 0.12 |
| C5 | The pixel key is cleared as 512 bytes for every draw; its words 48 to 127 are never written | `host/shaders.cpp` `MakePixelKey` | about 0.1 |
| C6 | The scissor takes two calls of libm's `ceilf` for every draw | `host/device.cpp` `Prepare` | about 0.1 |
| C7 | `Dumping()` is a call, three times a kept draw, that answers no for the whole run | `host/device.cpp` | 0.08 |
| C8 | "Was it demoted?" probes a table that is empty in a run without an unnoticed change | `jet2/port/device/verify.h` `Demoted::contains` | 0.07 |

## 4. Likely, each needs a measurement or a decision first

| # | Finding | ms a frame spent |
|---|---|---|
| L1 | Title only: the vertex program is interpreted on the CPU to place small draws (`PlaceOf`, `RunVertexProgram`) | 1.10 |
| L2 | A kept draw reads four words of its vertices and indices from cold memory, as a net against unannounced writes | 0.49 |
| L3 | `__aeabi_memset` is a scalar loop (the mixer's frame buffers, the pixel key, `Present`, the player's move) | 0.47 over all threads |
| L4 | The alpha test's proof is made afresh for every draw (`gpu_gxm.cpp`, `alpha.cpp`) | 0.38 |
| L5 | Two generation lookups a kept draw, each two acquire loads | 0.30 |
| L6 | The pixel shader lookup remembers one key; two alternating materials miss every time | 0.16 |
| L7 | `EnterCriticalSection` finds the current thread through emulated TLS | 0.18 over all threads |
| L8 | The 256 bytes of pixel constant inputs are gathered into a copy, then compared | 0.15 |
| L9 | The flight recorder formats a text line every drawn frame | 0.06 |

## 5. What the capture cannot say

- **The copies.** `memcpy` goes to `sceClibMemcpy` in SceLibKernel, whose code is not in the capture; one run there
  holds 312,407 samples (2.6 ms a frame over all threads). The vertex constant blocks are 500 to 855 KB a frame, so
  they are the likely largest part, but a sample has no thread and no caller. A cycle counter around the two copies
  (`encode.cpp`, the patched `device.cpp`'s copy to the program's constants) would settle it.
- The routines behind the kernel-side samples: the capture has no kernel module map. The game thread is on core
  inside system calls for only 0.18 ms a frame, so they belong to the other threads (the render thread's 200 us
  polling sleep is 12,420 calls and 0.8 ms a frame on core 1).
- The split of the divide, `memset` and TLS helpers by caller.
- Play: the capture is the title.

## 6. What follows from it

- The certain findings are worth about 1.2 ms of a 29.7 ms frame. With the likely ones and the smaller constant
  blocks the draw pass might lose 3 to 4 ms of its 22.
- At 60 fps the game thread has 16.6 ms: one tick (about 5 ms) and a draw pass of about 11 ms. The draw pass is today
  the game's own traversal (roughly 5 to 9 ms) plus the device layer, the recorder, the copies and the library
  helpers (roughly 13 ms). No list of small fixes halves it.
- Three cores are mostly idle. The remaining lever of the right size is to take the device layer off the game
  thread: the game thread records the Direct3D calls, and a second thread runs Jet2's device layer from the record.
  That needs its own design (what each call reads from the game's memory, and when).
