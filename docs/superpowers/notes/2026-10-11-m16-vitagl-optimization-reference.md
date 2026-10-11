# vitaGL reference for GXM optimization

Requested by the user on 2026-10-11. Source revision inspected:
`1a3b24765c0873f837ee0e8db4a554f01b8126c0`. These are mechanisms to compare
and measure, not imported implementation or performance results for JSRF.

| Reference mechanism | Relation to the current GXM path | Next measurement or requirement |
|---|---|---|
| CPU-oriented mapped allocations prefer RAM; GPU-oriented allocations prefer VRAM. [gpu_utils.c](https://github.com/Rinnegatamante/vitaGL/blob/1a3b24765c0873f837ee0e8db4a554f01b8126c0/source/utils/gpu_utils.c#L84) | Geometry uses uncached main memory; resident textures use CDRAM. The actual route's 3.25 GB geometry traffic is not a CDRAM-copy count. | Compare geometry-pool placement on identical draws, including CPU upload time, GPU time, waits and reserve. Avoid a wholesale move of CPU-rewritten data into CDRAM. |
| Stream/dynamic buffers select CPU-oriented storage and can use a circular scratch pool. [buffers.c](https://github.com/Rinnegatamante/vitaGL/blob/1a3b24765c0873f837ee0e8db4a554f01b8126c0/source/buffers.c#L340) | The backend already uses bounded mapped geometry slots. CPU fallback still allocates owned per-draw output before staging. | Measure fallback allocation/packing separately from GPU work; investigate arena reuse without changing output bits or ownership. |
| Shader uniform uploads are gated by dirty vertex/fragment values and use pooled uniform buffers. [custom_shaders.c](https://github.com/Rinnegatamante/vitaGL/blob/1a3b24765c0873f837ee0e8db4a554f01b8126c0/source/custom_shaders.c#L129) | Vertex and fragment bind paths currently populate each draw's uniforms. The earlier fixed-stage candidate improved its local uniform region by only about 0.97%. | Measure repeated identical payloads on the actual route before adopting a cache. Program switches, scene starts, clears and pool wrap must not retain stale bindings. |
| Recently used buffer revisions retire later; updates preserve previous bytes while referenced by in-flight draws. [buffers.c](https://github.com/Rinnegatamante/vitaGL/blob/1a3b24765c0873f837ee0e8db4a554f01b8126c0/source/buffers.c#L439) | Geometry slots fence vertex consumption; texture revisions fence fragment consumption. | Keep those actual completion fences when reducing allocations or copies. Frame-count age alone cannot establish completion in our asynchronous RHI. |
| Context setup initializes a uniform circular pool, and scene/display scheduling rotates bounded pools. [gxm.c](https://github.com/Rinnegatamante/vitaGL/blob/1a3b24765c0873f837ee0e8db4a554f01b8126c0/source/gxm.c#L398) | The route records 14,069 mid-scene flushes. The standalone replay makes pool-pressure experiments inexpensive. | Attribute each flush to geometry, uniform or other pressure before resizing. Account for depth history loads and peak memory when reducing scene splits. |

The Vita SDK Graphics guide sections 2.5, 3.2 and 3.5 supply the hardware
placement/coherency and completion rules. They remain authoritative; a wrapper
optimization is not proof of compatibility for our renderer. In particular,
avoiding depth/stencil stores is valid only when subsequent passes cannot read
that history. The current game does need preserved history in some passes.

First preserve the isolated draw regression from the
[game parity note](2026-10-11-m16-gxm-game-parity.md), then compare candidates
on those same snapshots and a production route without hash/readback overhead.
Razor CPU and GPU traces must be usable and correctly attributed before making
whole-game performance claims. No vitaGL speedhack flags, numeric guard
relaxations, larger pixel tolerances or new memory budgets are adopted here.

## GLES2 iteration and build options, 2026-10-11

The user restored VitaGL/GLES2 as the actual-game iteration baseline and
requested source/README build switches be considered after trace analysis.
The local clean reference checkout is
`6e7fe40292e8f1d10f9a94ff2cd2f4fb1ba452a5`; this is a source reference,
not proof of the installed archive's build flags. The baseline installed
`libvitaGL.a` digest is
`11e733b57b5cb486ea77d7d9e180ec6ab0fcf976f3e549059e0f5404d227c2a1`.
Rebuild candidates in isolated directories and retain each archive/build
command, matching game ELF/SELF and shader cache. Measure in JSRF.

| Build option | Source behavior and relevance |
|---|---|
| `INDICES_SPEEDHACK` | Omits instancing/index-source selection; JSRF's RHI uses U16, non-instanced draws. Candidate for a measured rebuild. |
| `NO_DMAC` | Changes the copy implementation; inspect copy samples/transfer sizes before selecting it. |
| `BUFFERS_SPEEDHACK` | Removes retention of recently used buffers during subdata updates. Vita draw-relative uploads currently use fresh `BufferData`, so this is not the primary copy path. |
| `DRAW_SPEEDHACK` / `DRAW_SPEEDHACK=2` | Can bypass client-attribute copies. Our VBO path and GPU-visible storage lifetime must be checked before using it. |
| `SAMPLERS_SPEEDHACK` | Removes checks for missing sampler slots. Specialized shaders can leave gaps; verify each active program's sampler layout first. |
| `CIRCULAR_POOL_SPEEDHACK` | Reuses one pool instead of rotating frame pools. Requires completion/lifetime proof. |
| `READBACKS_SPEEDHACK` | Not relevant to runs without readbacks; keep image qualification exact. |

References: [README build switches](https://github.com/Rinnegatamante/vitaGL/blob/6e7fe40292e8f1d10f9a94ff2cd2f4fb1ba452a5/README.md),
[Makefile](https://github.com/Rinnegatamante/vitaGL/blob/6e7fe40292e8f1d10f9a94ff2cd2f4fb1ba452a5/Makefile),
[custom shader submission](https://github.com/Rinnegatamante/vitaGL/blob/6e7fe40292e8f1d10f9a94ff2cd2f4fb1ba452a5/source/custom_shaders.c),
[buffer updates](https://github.com/Rinnegatamante/vitaGL/blob/6e7fe40292e8f1d10f9a94ff2cd2f4fb1ba452a5/source/buffers.c),
[copy implementation](https://github.com/Rinnegatamante/vitaGL/blob/6e7fe40292e8f1d10f9a94ff2cd2f4fb1ba452a5/source/utils/mem_utils.h).

The first GLES2 late-title PC sample has 846,998 process samples over
1,332.2 ms, including 14.68% in worker job polling. Vertex kernels, input
gathering, clip conversion and translated memory/call helpers are prominent.
Kernel-module attribution and unresolved samples remain separate. This is
a selection signal, not exclusive elapsed time or proof that a VitaGL flag
will improve the route. CPU frequency warnings and PFT dropped callgraphs
remain disclosed in the [Razor evidence](2026-10-10-m16-razor.md).
