# M3a carry-overs

Findings from the M3a reviews (plan `docs/superpowers/plans/2026-10-02-m3a-frames-on-screen.md`) that were judged not to block M3a, kept here so M3b and later work can find them. Each has the file and line it concerns as of the M3a branch head.

## Raised for M3b (status after M3b)

- **AddRef with parent recursion. Still open.** M3b did not need it: up to frame 12300 the game only ever binds the back buffer and the auto depth surface (facts note `2026-10-04-m3b-facts.md` §8, item 2), so no texture level is bound as depth. `D3DDevice_GetDepthStencilSurface` (libs/xd3d8/src/device.cpp, `Common += 1`) still differs from 0x0018DA70, which calls `D3DResource_AddRef` 0x00192950 and AddRefs the Parent when a surface's refcount is 0; the same applies to `GetBackBuffer` and a future `GetRenderTarget`. Fix it with render-to-texture.
- **Initial viewport. Resolved in M3b** (plan Task 5): the default state loaded at `Direct3D_CreateDevice` includes the whole-target viewport {0, 0, 640, 480, 0, 1}, as SetRenderTarget 0x0018D0F0 leaves it in the original (`D3DDevice_Reset` re-runs SetRenderTarget, which resets the viewport again, but does not reload the defaults); tested by `tests/xd3d8/test_default_state.cpp` ("CreateDevice sets all ten transforms from the table's identity and a whole-target viewport").
- **SetRenderState_Simple mapping. Not needed.** The game writes the `D3D_g_RenderState` slot of each simple state itself right after `SetRenderState_Simple` (facts note §11 shows the pattern), and M3b's draw snapshot reads those slots. The recorded (method, value) pairs stay for diagnostics only.
- **Draw counting.** `DrawCounters` counts per draw kind, not per primitive type. Still open after M3b: `DrawCounters` and its `d3d: first ...` lines are kept as they were; the new `DrawStats` (spec M3b-D9) counts executed and skipped draws by reason, not primitive types.
- **Surface notes §2.2 corrections.**
  - SetVertexShader's dirty bits are conditional in the original (0x001904D4–0x001904EE): 0x400 only when `[old+0x10] != [new+0x10]`, 0x1200 only when `[old+4] != [new+4]`. xd3d8 ORs them every time (a documented superset; the game only ORs into the word).
  - Draws do write 0x0019DED8: CDevice_SetStateVB (0x00196520) and CDevice_SetStateUP (0x001966EA) rewrite it. The notes and libs/xd3d8/src/draws.cpp:4 say no draw writes a dirty bit.
- **MultiSampleType in GetDesc.** libs/xd3d8/src/resources.cpp compares with the current render target's Data; the original 0x00192F50 compares with back buffer 0 (device+0x207C). Notes §C states it wrongly too. No effect while MultiSampleType is 0x11.
- **GPU address-space use.** The D3D12/Vulkan driver loads into the 32-bit process before guest allocations. Contiguous allocations below 2 GB were fine in M3a; recheck when textures become real. Next-fit reservation (libs/xplat/src/win32/vm.cpp) also scatters long-lived blocks over the range below 2 GB. Rechecked in M3b: the five 60 s integration runs and the hand check (to frame ~3500, every title texture uploaded, with the GPU driver loaded) logged no allocation failure (`0xC0000017`). Recheck again when stages load (M4).

## Threads and timing

- **Cross-thread NtSuspendThread** of a running thread is still unimplemented (libs/xkrnl/src/ps_thread.cpp). CRI's busy "idle counter" thread 0x0013B180 therefore spins at host HIGH once CRI's lock hooks (0x0013B0A0/0x0013B0E0) first resume it. Pacing held on 2, 4 and 32 logical CPUs (trap-loop note). A safe implementation needs an in-kernel handshake, so a thread is never suspended while holding a host lock. A cross-thread suspend of a thread that has suspended itself could be counted safely today.
- **Timer/DPC thread priority comment.** libs/xkrnl/src/ke_timer_dpc.cpp:199-202 says HIGH is the top of the guests' range. `host_priority` maps an increment ≥15 to TIME_CRITICAL, and CRI's lock hooks raise the caller to 0xF. Correct the comment, or justify TIME_CRITICAL.
- **xdsound lock.** The original critical section 0x001BA050 is recursive; xdsound's std::mutex is not. That is safe only while xdsound never calls guest code (M6 mixing must keep it that way). AGENTS.md's "take no other lock while holding one" overstates it: the pool, contiguous-memory and log locks are taken under it. Reword the rule to "only leaf kernel locks".

## Audio (M6)

- `SetCurrentPosition` does not call `detail::update` first, so a one-shot that ran out unobserved restarts from the new position.
- A playing zero-byte buffer never ends. `SetEffectData`'s size check can wrap on x86 (use uint64_t). Lock writes `*pn2` when `pp2` is NULL. `GetCaps` dwFreeBufferSGEs is 0 (no initialiser found in Ghidra).

## Smaller items (fix when touching the file)

- libs/xd3d8/src/shadows.h `in_region`: `address + 4 <= End` wraps for addresses ≥ 0xFFFFFFFD; use `address <= End - 4`.
- libs/xd3d8/src/vblank.cpp raster model: vblank is placed at line 0 and lines 480–524; the NV2A raises its interrupt at the start of vblank (spec §4.3 describes the implementation).
- `SetTile` keeps ZStartTag/ZOffset that 0x0018E160 zeroes when Flags bit 31 is clear. `CreateVolumeTexture` has no Depth bounds. CopyRects uses memcpy where src may equal dst.
- CreateDevice: BackBufferCount outside 1–2 returns INVALIDCALL without warn_once; interval DEFAULT (0) is treated as IMMEDIATE; an unknown format aborts.
- Test gaps: FrameQueue wake-up is not timed; the null backend lacks multi-pass tests; the sticky window close is untested; the next-fit wrap pass is untested; the raster-status test only asserts InVBlank ∈ {0,1}; DeletePixelShader's forget is untested.
- Docs: trap-loop note "every window within 0.3%" versus a 59.64 (−0.5%) row; symbols/redirect_overrides.csv's XGCompressRect reason omits 0x0017D716; gap_notes.md rename evidence for 0x0019E4BC/0x0019E523 has small slips.
- Longer term: export each XDK function's `RET n` stack bytes into xdk.csv and test each replacement's argument count against it. A wrong count in a rarely called stdcall setter would silently corrupt the guest stack.

## From M3b (known approximations, for M5 and later)

- Pixel shaders PS 1 and PS 4 (the characters) are drawn as texture × diffuse (spec M3b-D8); register combiners are M5.
- Fixed-function lighting covers emissive, ambient and one directional light; other lights `warn_once` and are ignored. Every lit draw before the title saturates to white, so this is exact there (facts note §8).
- Fixed-function draws get the NV2A's 0.53125-pixel screen-space offset through a shifted viewport, but not its 1/16-pixel snap of each vertex; pre-transformed draws get both (plan ruling R7).
- Normals reach camera space through WORLD·VIEW's upper 3×3, not its inverse transpose, which differs only under a non-uniform scale (spec M3b §4.4).
- Fog, point sprites and vertex blending are not drawn (never enabled before the title). The three single-pixel point draws per title frame draw as size-1 points.
- A texture updated in the middle of a frame after an earlier draw of that frame used it is not modelled (plan ruling R3).
- The writer of STENCILPASS ZERO (seen in the census, facts note §8) was not located (facts note §11).

## From the M3b final review (post-merge follow-ups)

- **Bound guest reads by their allocations.** Guest index reads should be bounded by the `SetIndices` buffer's allocation, and texture level reads (libs/xd3d8/src/texture_cache.cpp `upload_levels`) by the texture's allocation. Vertex reads are already bounded and skip with reason `range` (spec M3b §4.6); these two are not, and must not add a new skip reason ("range" covers vertices only).
- **xshader's MSVC-only flags.** libs/xshader/CMakeLists.txt adds `/O2` for Debug unconditionally inside `$<CONFIG:Debug>`; guard it with `$<CXX_COMPILER_ID:MSVC>` as well before another compiler (GLES/Vita targets) builds the library.
- **GPU readback tests before M5.** tests/rhi/test_sdlgpu.cpp checks pre-transformed, fixed-function colour, BC textures, stencil and clears on the GPU, but not the lit path, texture-coordinate generation or the BLENDTEXTUREALPHA stage op; add probe readbacks for those before M5 changes the pixel path.
- **Stride truncation.** libs/xd3d8/src/draw_recorder.cpp:244 stores `uint16_t(stride)`; a stream stride above 65535 is truncated, and the truncated layout can fail the frame's validation, which ends the process. It should be a counted skip with a `warn_once` (spec M3b-D9), not an exit.
- **Worker sizing on machines with 4 or fewer logical CPUs.** `min(4, logical CPUs − 1)` workers (spec §4.5) plus the game thread leave nothing for CRI's busy "idle counter" thread (see "Cross-thread NtSuspendThread" above) and the render thread. Measured in the final fix wave with the process limited to 4 logical CPUs (facts note §10.1.1): the title's first pacing window fails (about 55-57 fps) whatever the worker count, 1 to 4, so sizing alone is not the fix; implementing the cross-thread suspend, which would stop CRI's thread spinning, is a more likely lever (untested). `xplat_cpu_count` reports the machine's CPUs, not the process's affinity.
- **The frame-190 hitch with a shown window.** The final review saw a main-thread hitch around frame 190 when the window is shown (not with `--hidden-window`). Not investigated; the render loop's slow-step warning (`render: <step> took <ms> ms at frame <n>`, README) names it when it passes 100 ms.
- **Commit 3acf765 does not link on its own.** Mark it `git bisect skip` when bisecting M3b.
