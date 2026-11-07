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

*Compat.* `--gxm-gles2-compat` removes the differences from GLES2 (M17-D1), so a compat draw keys the bounded program
whatever the option says (the M27 review).

*Estimate.* psp2shaderperf over the d415 bank's 276 bounded programs: 100,201 cycles as built, 41,985 with changes 1 and
2. The device result decides.

### Result

s111 (2026-11-06, g1b = 3bc1da0e GPU-timing SELF, bank g1, serial + front thread, heavy window 1171-1441, off/on/off in one
session): GPU active 18.61 / **16.05** / 18.63 ms a frame, vertex jobs 32.35 / **22.15** / 32.35 ms summed over the cores,
fragment jobs unchanged (37.8), submission to fragment end 18.32 / **15.73** / 18.34 ms. The frame rate is unchanged
(27.0 fps: the game thread bounds serial mode; overlap stayed at 22.5 fps). Free-running probes cannot be compared (the
flyover's timing drifts between runs, s112). s113, deterministic probes (`--deterministic`, the same content at a
frame): frame 1300 differs in 10 of 307,200 pixels, frame 1400 in 22, single edge pixels of NV2A-drawn objects (the bus,
characters), max channel difference 77 and 161.

*Ruling (the user, 2026-11-06):* "It should become the default, but we need to make sure overlap mode renders
correctly without vertex desync." `--gxm-native-vertex-math` defaults to on; this amends M16-D3a for the GXM renderer:
a bounded-qualified NV2A draw keeps its bounds proof but not the NV2A's last bits (`=off` restores them). The overlap
check: consecutive-frame probe bursts under `--draw-thread overlap` (normal mode only, so a visual check, not a pixel
compare), on the title's heavy scene and the Dogenzaka stage.

## M27-D3: the region certificate (alpha-tested draws that never discard)

Every draw of the heavy window keeps the game's alpha test (GREATER 0, M18-D4.17), so every one is a punch-through
primitive for the ISP, and hidden-surface removal cannot defer its shading. The scratch ablation g1x (s110: every stage
fragment key certified Always, wrong pixels at cut-outs) measured what that costs: fragment jobs 37.8 to 16.2 ms a frame
summed over the cores, GPU active 18.6 to 13.1 ms, shaded pixels 2.34 to 1.63 million a frame.

The M17-D20 certificate drops the discard only when both stage textures are opaque at every level. A texture with
cut-outs (a fence, a sign, foliage) is opaque in most of its area, and most draws sample only part of their texture.
`detail::TextureAlphaBlocks` keeps, for each level, a bitmap of the 4x4 blocks that hold a texel which is not opaque (the
whole-level rule of `opaque_texture_level` applied block by block); `opaque_stage_vertices` also returns each stage's UV
box; and `KeyDeriver::alpha_certified` certifies a draw whose every non-opaque texture is opaque over the texels its box
can read at every declared level: the bilinear pair of u x size - 0.5 with one texel of margin, wrapped, clamped, or the
whole texture for a mirrored coordinate outside [0, 1]. With every vertex's w positive (the certificate's own condition),
a pixel's perspective-correct UV is a convex combination of its vertices', so the box holds every UV the draw samples. The
margin covers the interpolation's rounding only near the texture, so a box with |u| or |v| above 64 is not certified (a
float ulp of u there is 2^-17, 1/128 of a texel of a 1024 level). Under `--gxm-gles2-compat` a texture bound at two
stages is sampled with the later stage's addressing at both (M17-D1), so compat certifies whole opaque textures only.

*Run summaries (s114, s116).* The per-draw scan cost the render thread 61 ms a frame on the heavy title (execute 27.7 to
88.7 ms). What the certificate needs from a vertex run does not depend on the draw's transform (`detail::RunSummary`:
the bounds, the diffuse verdict, the position box and the UV boxes, `summarize_stage_run`), so the key deriver keeps it
for a resident run until `resident_epoch()` moves, keyed by the run and its layout's attributes; an arena run's is made
afresh. Per draw, `summary_certifies` checks the material, the biases, the transform's bounds and w at the position
box's eight corners in double precision: w is affine in the position, so its least value over the box is at a corner,
and the margin's magnitude term is convex, so its greatest is at one too (stricter than the per-vertex test: the
census's certified draws went from 169.3 to 167.1 a frame). The region test then read every block of a level one by one
(about 6 ms a frame more); it reads a row's blocks 64 at a time (s117: execute 27.2 to 29.3 ms a frame).

*Bank.* The certificate makes a stage key's compare depend on the draw's UVs and camera, so a draw may key Always where
every collected run keyed Greater, or the reverse; the bank builder adds the other compare of every Greater or Always
stage key (origin `compare-twin`).

*Result (s117, g5 = 15421c1c against g1b, serial + front, heavy window).* GPU active 18.6 to 14.0 ms a frame (vertex
jobs 32.3 to 22.1, fragment jobs 37.8 to 30.1 ms summed over the cores, with D2); deterministic probes of the
certificate's builds equal the builds before it pixel for pixel (s114, s116).

PC census (fast_route213 heavy window, a frame): 169.3 of the 540.5 masked draws become opaque; 27.9 flush-alls appear (an
opaque draw after a masked one in the same pass; 0 if each pass drew its opaque draws first).


## M27-D4: overlap's update stores reach the front before the next job (found checking D2 under overlap)

The user's condition on D2 was that overlap mode render without vertex desync. s115 (g3, overlap + front thread, 30-frame
probe bursts on the title's heavy scene and the Dogenzaka stage, native vertex math on and off) rendered cleanly: the
frame-to-frame change is smooth in all four bursts, and the bank, recorder, replay, mirror and fast-lock checks read 0.
One counter did not: "stores off the game thread" 5,000-6,900 a run, with native vertex math on or off.

A PC run of overlap + front (60 s of fast_route213, `--renderer null`) reproduced it (1,450), and a scratch diagnostic
named the store: every one is `D3D_g_RenderState[83]` (0x0019E22C, FOGTABLEMODE; the update's inlined render-state
writer 0x00150970 writes the fog states 83-86, M18 facts note), on the game thread. Under overlap the game thread hands
the front to the draw thread before it posts a job and runs the next update meanwhile, so its fog stores were made while
it was not the front's owner: counted, not logged, and the front drew with the previous fog until a sync row. Serial order
puts the update's stores after the job's draws and before the next job's, so they are now held, by 8-byte snapshot chunk,
while the game thread has given the front away, and marked when it comes back (`detail::front_owner_changes`, called by
`take_front` and `restore_front`): the game thread's next call carries them, before the next job is posted. A store from
any other thread is still foreign. The PC run: 1,417 stores held, 0 off the game thread; the front line names the held
count (`stores held across a draw job <n>`). What is held is marks, not bytes: as for every marked store, the front reads
the chunk's bytes when the next call carries it, so a job that itself marks a chunk the update writes (state 82 shares
one with 83, 87 one with 86) picks up the update's value in the middle of the job, as it did before D4.

*Overlap is not GPU- or core-bound now (s117, s118).* Under overlap + front the heavy window runs at 43.4 ms a frame with
the GPU active 14.0 ms and the render thread busy 31 ms; CPU1 (game thread 20.4 + front 20.1 ms) has 1.6 ms idle, but
moving the front to CPU3 and the recorder to CPU1 (scratch g5c) left the frame at 43.8 ms: the frame is set by the chain
between the game, draw and front threads, not by one core.

*The chain, from Razor CPU captures (s119, s120; a sampling build of 28e4eb01, heavy ticks 1413-1683, overlap + front,
catch-up 3; times from the capture's ThreadBar and SyscallBar tables over its steady frames).* Frames alternate about
37 and 48 ms (1.5 ticks a frame), 42.9 ms on average; serial + front runs 38.2 ms with the game thread busy throughout.
Under overlap the draw thread runs 25 ms a frame and waits 16.4 ms a frame for a semaphore the game thread posts; the
game thread runs 21 ms, and for 13 ms a frame it is ready but CPU1 runs the front, which boot.cpp places there four
levels above it, spinning up to 200 us for records before each sleep (about 5 ms a frame of the front's 19). Neither
change helps: without the spin the frame was 42.5 ms, and without the spin four levels below the game thread 44.4 ms,
against 42.8 and 43.0 for the build itself (A-B-C-A, s120). The game thread's freed time went into the M19-D10 reverse
gate's polls (5.0, 9.2, 20.5 ms a frame) and into longer turn joins (63.6, 80.1, 96.9 s a run): the update's gated
methods wait for the draw's pass and the draw waits for the update's post, so the two threads' work (21 and 26 ms) adds
up nearly in series, and overlap (23 fps) is slower than serial (26.4 fps) on this scene. The placement stays as it is;
the lever is the reverse gate. In these builds the render thread also spends about 5 ms a frame in sceRazorCpuSync and
sceGxmPadHeartbeat (display_vita.cpp), which only a Razor build makes.

*The reverse gate by class (s121 to s124; ad9c232c's exit lines; GPU-timing builds, overlap + front, catch-up 3, window
1081-1231, A-B-A).* On the heavy title every gate wait is a class drawn in pass 0x100: the H class (127 waits in the
window, 5.8 ms each), and with H's row removed the 0x290 class took the same waits (s122). The gate opens when pass 0x200
begins, about 25 ms into a 32.6 ms job, and the update then runs 19.6 ms more before it posts the next job: 25 + 19.6 is
the frame. The pass order is the table at 0x001EB880 (`FUN_00012c80` walks it once a camera): each row a mask and one or
two draw parameters, pass 0x100 with 7 and 8. Parameter 7 is the H and 0x290 draws' visibility test (`FUN_000b9b50`, a
model's sphere through the matrix stack and the renderer object's +0x9C), parameter 8 their rendering, so the pass draws
and cannot be moved whole. Upper bounds, none of them exact: without the three pass-0x100 rows (H, W, 0x290; W and 0x290
are drawn live, so their D14/D16 races return) 23.51 fps against 23.05 and 23.13 (s123); with the overlap front's spin
off as well 26.19 against 23.09 and 23.02 (s124), CPU1 then idle 0.84 ms a frame (game thread 21.5, front 14.1). Each of
the two alone gained nothing (s120, s123): they hide each other. Over the whole route the G class's gate also waits about
10,600 times (24 s), in the gameplay scenes, not the title.
