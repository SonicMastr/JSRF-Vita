# M27: GPU time on the title's heavy window

Status: in progress (2026-11-06). The user's direction: "Time for GPU time optimizations and shader optimizations".

## Why

The title's flyover (fast_route213 frames 1171-1441, ticks 1413-1683) is the port's heavy window. With the D3D front on
its own thread (M26) and the M19 overlap, no CPU thread is saturated there any more (s103-s107), and the GXM gpu-window
lines say the GPU is what is left: the render thread waits for it 0 ms a frame, and a frame's last scene takes 24.9 ms
from submission to the end of its fragment work in serial mode, 32.0 ms under overlap (s107). The Razor GPU live metrics
of the window (w9x, 2026-10-20; the renderer has not changed the GPU's work since) put the GPU active 17.3 ms of each
frame, its vertex jobs at 29.2 ms and its fragment jobs at 35.5 ms a frame summed over the four USSE cores, two scenes a
frame (the game's and the present), no partial render: 98,040 primitives in and 23,639 out, 254,941 vertices in. A frame
serializes its scene's vertex work before that scene's fragment work, so both shares count.

## M27-D1: what each vertex family shades (the census)

`--rhi-census` splits the vertices the SGX's reuse FIFO shades (FrameCensusShading's "as drawn") by the vertex family and
lowering of the renderer's key: `vertex_families` with `fixed` (fixed-function and pre-transformed), `nv2a_strict` and
`nv2a_bounded` (bounded or native, by the key), each `{draws, shaded}`, per window and in all.

Heavy window, fast_route213, `--deterministic --renderer null`, a `JSRF_FAST_VERTEX_LOWERING` build (2026-11-06), a frame:

| Family | Draws | Shaded vertices | psp2shaderperf cycles a vertex (bank d415) |
|---|---|---|---|
| fixed-function | 332.0 | 126,796 | 7-24 |
| NV2A bounded | 241.4 | 39,429 | 14-2,030, median 291 |
| NV2A strict | 3.1 | 260 | not analysed (branches) |

So the NV2A programs, a quarter of the vertices, are most of the vertex work: at the median cost they are about 85-90% of
the cycles. Nearly every NV2A draw already qualifies for the bounded lowering.

## M27-D2: the native vertex lowering (`--gxm-native-vertex-math`)

The bounded lowering (M16-D3a, M17-D9) reproduces the NV2A's bits for bounded inputs: every product of finite factors
goes through a zero select (+0 for a zero product, which also keeps psp2cgc from fusing it), a dot product is four
scalar products summed left to right, and every relative constant read clamps its own index. That costs most of a
program's cycles: a median skinned program (two-matrix blend, nine relative reads) is 304 cycles; with plain products
187, with hardware dots 134, with a0 clamped once 96.

`xshader::VertexArithmetic::Native` (Cg only; the GLSL dialect refuses it) keeps the bounded lowering's bound tracking and
its choice of helpers (a value the bounds do not prove finite keeps the strict helper, as in Bounded), and changes three
things:

1. A product of finite factors is a plain multiply (`nv_mulf`, `nv_mulf4` return `left * right`): no zero select, so a
   zero product may be -0 and psp2cgc may fuse it into a MAD.
2. A DP3, DP4 or DPH whose products are all finite is `dot()` (plus `nv_b.w` for DPH): the USSE's sum, not the NV2A's
   left-to-right one.
3. A relative read is `nv_constants[nv_a0i + row]`, where every ARL sets `nv_a0i = int(clamp(nv_a0f, -lowest,
   193 - highest))` over the padded rows the program reads relatively (`nv_a0i` starts at that clamp of 0). Every a0
   for which each read lands in the 194-row buffer is unchanged; an a0 that would send some read of the program outside
   it reads a clamped row where Bounded reads a zero one.

The window-to-clip tail, the colour clamps, RCP/RCC/RSQ/EXP/LOG/LIT and the constant layout (the padded 194-row buffer
for a relative program) are the bounded program's.

*The deviation.* Positions and colours may differ from the NV2A's (and the CPU reference's) in the last bits, and the sign
of a zero product may differ. That departs from M16-D3a's bounded exactness, so the lowering is a run option, off by
default: `--gxm-native-vertex-math=on|off`. Turning it on by default changes a binding rule and is the user's call, made
on the device result below (performance and probe images).

*Keys and bank.* `Lowering::Native = 2` in the NV2A vertex key. `KeyDeriver::set_native_vertex_math(true)` keys Native
where it would key Bounded; the strict key stays the fallback (M17-D11), and the uniform planner and the program cache
treat Native as Bounded (the padded block). The bank builder adds the native twin of every bounded key (origin
`native-twin`) and the strict twin of every bounded or native key, and compiles native programs as bounded ones
(`-O3 -nofastmath`; fast math measured one to six cycles dearer), held to the same parallel-mode, branch-free rule.

*Estimate.* psp2shaderperf over the d415 bank's 276 bounded programs: 100,201 cycles as built, 41,985 with changes 1 and
2. The device result decides.

### Result

Pending (device session s109: the same GPU-timing SELF with the option off and on, GPU live metrics on the heavy window,
probe images compared within the session).
