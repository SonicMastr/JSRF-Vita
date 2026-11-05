#pragma once
// xd3d8: Xbox D3D8 replacements (spec M3a §4.3). The host registers every row of replacements() as an XDK
// replacement; each function's convention is the one xdk.csv records for it (plan Task 1). M3a records frames for the
// render thread and keeps the game-visible state coherent; draws are counted no-ops.
#include <rhi/rhi.h>
#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>
#include <xd3d8_back/capture_copy.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <string>
#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8 {

// The XDK's D3D data in the XBE image (spec M3a-D5): D3D_g_pDevice (0x0019DCE0) up to just past D3D_SetPushBufferSize's
// globals (0x0019E32C). Game code reads and writes slots in here directly (notes survey §2).
constexpr DWORD kD3DGlobalsBase = 0x0019DCE0;
constexpr DWORD kD3DGlobalsEnd = 0x0019E340;

// The XDK's default-state tables in the XBE image (spec M3b-D7; facts §5), all in the D3D section: the 4x4 identity
// matrix at 0x0019A170, the texture-stage byte table at 0x0019A5A0 (32 bytes) and the render-state dword table at
// 0x0019A5C0 (89 dwords, states 57-145, ending at 0x0019A724). xd3d8 reads them at CreateDevice only: Reset keeps
// the state (0x0018D040).
constexpr DWORD kD3DTablesBase = 0x0019A170;
constexpr DWORD kD3DTablesEnd = 0x0019A724;

struct Services {
    rhi::FrameQueue* frames = nullptr;   // where Swap hands frames to the render thread; null drops them (tests)
    uint8_t* d3d_globals = nullptr;      // host address of guest 0x0019DCE0 (the mapped XBE), or a test buffer
    const uint8_t* d3d_tables = nullptr; // host address of guest kD3DTablesBase (the mapped XBE), or a test buffer
    // Called by Swap with the presented frame's number, on the game thread, after the frame is handed over and before
    // the vblank wait: the host's per-frame lockstep hash (spec M4b-D8). Null: nothing (normal runs, tests).
    void (*frame_presented)(uint64_t frame) = nullptr;
    bool gpu_vertex_recording = false;
};
void set_services(const Services& services);
// Publish the renderer's experimental owned-vertex capability before any
// guest thread starts. Tests may change it only between synchronous draws.
void set_gpu_vertex_recording(bool enabled);
// Spec M18-D4.11 (--d3d-resident): whether draws may name a quiet stream-0 vertex buffer where it lies in guest memory
// instead of copying it. Only for a renderer that reads resident runs (gxm, null), with rhi::set_resident_memory set to
// the guest block. Set before CreateDevice, which applies it.
void set_resident_vertices(bool enabled);
// Spec M18-D1 (--game-phase-timers, normal mode only): Swap calls `began` first thing and `ended` last thing, after its
// vblank wait, with the number of the frame it presented; both on the game thread. They must not throw or take a lock
// a guest thread may hold. Set before the guest runs; null: none (set_services leaves them as they are).
using SwapBegan = void (*)();
using SwapEnded = void (*)(uint64_t frame);
void set_swap_observers(SwapBegan began, SwapEnded ended);
// Spec M18-D10 (--frame-digest-log, deterministic runs only): called with each finished frame on the thread that
// records it, right before the frame is handed to the FrameQueue, so a frame the queue drops is seen too. It must not
// change the frame. Set before the guest runs; null: none (set_services leaves it as it is).
using FrameFinished = void (*)(const rhi::FrameList& frame);
void set_frame_finished(FrameFinished finished);
// Spec M18-D4.5 (--d3d-recorder, --d3d-ring): how the Direct3D recorder's back runs the packets the front hands it.
//   Inline:   at once, inside each call (today's behaviour; the default).
//   Deferred: copied into a ring of `ring_bytes` (a power of two) and run on the calling thread only when a wait needs
//             it: frame N's packets during Swap N+1, or earlier when the ring is full. Deterministic runs only (the
//             identity runs and the tests).
//   Thread:   copied into the ring as in Deferred, and run by the recorder thread as they arrive, while the game
//             thread goes on; a Swap waits only until the previous frame's Present has run (spec M18-D4.3, D4.6).
// Set before CreateDevice, which applies it.
enum class RecorderMode { Inline, Deferred, Thread };
// Spec M18-D4.5, D4.6: the recorder thread's placement in Thread mode. `placement` is its own, the lowest (191 on the
// Vita); `boosted` its level while the front waits on it or it holds the FrameQueue's lock (NORMAL on a desktop; on the
// Vita its own 191, no boost, since plan Task T4.6). With `may_spin` the thread spins up to 50 us for its next packet
// before it sleeps (only with --thread-layout m18, where nothing else runs at its priority). Every sleep of the
// handshake is limited to `timeout_us` (spec M18-D4.6: 1 ms).
struct RecorderThreadConfig {
    xplat_placement placement{0, 0, XPLAT_PRIORITY_LOW};
    xplat_placement boosted{0, 0, XPLAT_PRIORITY_NORMAL};
    bool may_spin = false;
    uint32_t timeout_us = 1000;
};
// Set before CreateDevice, which starts the thread in Thread mode.
void set_recorder_thread(const RecorderThreadConfig& config);
// Spec M18-D4.2 (--d3d-copy): how the front copies a packet's views into the ring in Deferred and Thread mode
// (xd3d8_back/capture_copy.h): CaptureCopy::Prefetch, the default, or CaptureCopy::Plain (memcpy). Set before
// CreateDevice, which applies it.
void set_capture_copy(CaptureCopy copy);
// Spec M26 (--d3d-front): where the Direct3D front runs.
//   Inline:   inside each call, on the game thread (today's behaviour; the default).
//   Deferred: the game thread logs each call and runs the log itself at every drain (a sync row, Swap); deterministic
//             runs only, the identity test of the log's records.
//   Thread:   a front thread runs the log as it fills, while the game thread goes on.
// Deferred and Thread need the native host: every D3D row's `front` entry installed in place of its adapter, and the
// translation's shadow-store hook set to front_shadow_store.
enum class FrontMode { Inline, Deferred, Thread };
struct FrontLogConfig {
    FrontMode mode = FrontMode::Inline;
    uint32_t block = 0;    // the log: the guest address of `bytes` of committed guest memory nothing else uses
    uint32_t bytes = 0;    // a power of two, at least 64 KiB
    xplat_placement placement{0, 0, XPLAT_PRIORITY_NORMAL};   // the front thread's
    bool may_spin = false;                                    // the front thread spins up to 200 us before it sleeps
};
// Set before CreateDevice, which starts the log.
void set_front_log(const FrontLogConfig& config);
FrontMode front_mode();
// The translation's shadow-store hook in Deferred and Thread mode (game::recomp::g_shadow_store_hook): a store of `size`
// bytes the game made at `address`, which overlaps the shadow region, becomes a store record. The game thread only.
void front_shadow_store(uint32_t address, uint32_t size);
// Runs (Deferred) or waits for (Thread) every call logged so far: the host's drain before game code that rewrites
// memory the front may still read (the XGRAPHC header setters). Nothing in Inline mode or before CreateDevice.
void front_drain();
// `d3d front: <mode>, calls <n> (<MiB> MiB), stores <n>, game rows <n>, syncs <row>/<destroys>/<game buffer>/<oversize>,
// drains <n> (<ms> ms), room waits <n> (<ms> ms)`, from the counts the last Swap published; empty in Inline mode.
std::string front_log_line();
// Spec M18-D4.1: what each replacement row does, checked by driving every row (tests/xd3d8/test_row_classes.cpp).
//   FrontOnly:      front state only; no path through the call sends a packet.
//   FrontAndPacket: front state, and on some path one or more packets for the back.
//   Exempt:         no entry check: BlockUntilVerticalBlank and d3d__FUN_0018D660 (the raster status) may run on any
//                   thread; front only.
enum class RowClass { FrontOnly, FrontAndPacket, Exempt };
// The class of the row `name` (a name replacements() lists).
RowClass replacement_class(const char* name);
void set_recorder_mode(RecorderMode mode, size_t ring_bytes);
// Runs every packet still pending (deferred mode) on the calling thread, when that is the front (the thread that called
// CreateDevice, found by its thread id), and logs the recorder's lines (spec M18-D10). Idempotent. Each host calls it on
// its exit path, on the render thread, where it only logs: the game thread may be inside a call, and the ring has one
// producer and one consumer (spec M18-D4.3's teardown row). Before CreateDevice it does nothing.
void stop_recorder();
// Spec M18-D10: logs the recorder's lines now, on any thread, as stop_recorder off the front does: they read what the
// front published at its last Swap and the counts each thread keeps itself. The hosts log them at every census window's
// edges, so a window's recorder counts are the difference of the lines around it. Before CreateDevice it does nothing.
void log_recorder_lines();
// Spec M18-D4.1: xd3d8 entries made on a thread other than the one that called CreateDevice (BlockUntilVerticalBlank and
// the raster status excepted), which must stay 0: front state has no lock. Any thread.
uint64_t foreign_entries();
// Spec M19-D2 (jsrf-native's serial draw thread): the front's owner, and its handoff to the host thread that runs a
// draw job while the owner waits in host code. take_front makes the calling thread the front (its host stack range and
// thread id) and returns the owner before it; restore_front gives the front back. Only the owner, or the thread it
// handed the front to, calls them, and never while the other is inside an entry.
struct FrontOwner {
    uintptr_t stack_low = 0, stack_high = 0;
    uint64_t thread_id = 0;
    bool known = false;
};
FrontOwner take_front();
void restore_front(const FrontOwner& owner);
// The calling thread as a front owner, without making it the front (spec M19-D4: the overlapped draw thread names
// itself once, and the thread that posts its jobs hands it the front before each and takes it back after the join).
FrontOwner this_thread_as_front();
// Spec M19-D4: called by an entry from a thread other than the front's, when set (null by default: the entry is only
// counted). The hook returns true when it made the calling thread the front (the overlapped draw thread's join); the
// entry then runs as the front's and counts in joined_entries. False: counted in foreign_entries, as without a hook.
// Set before guest threads start.
using ForeignEntryHook = bool (*)();
void set_foreign_entry_hook(ForeignEntryHook hook);
// Entries the hook made the front's.
uint64_t joined_entries();
// Spec M18-D1 (--d3d-discard, a measurement mode refused with --deterministic, --probe-frames and --record-frames): with
// it on, xd3d8 records no draw and no texture. Every draw entry returns right after its counters (DrawCounters, the
// "d3d: first ..." lines), End records nothing, and CreateTexture creates no rhi texture, so nothing is ever uploaded;
// the frames keep their passes, clears and Present, and Swap paces as before. Nothing the game can see changes: the
// shadow globals, every return value and Swap's waits are the same, so the guest runs exactly the same code. Set before
// the guest runs.
void set_discard_recording(bool discard);
// Spec M24-D0 (--d3d-change-census <first>-<last>, a diagnostic): for presented frames first..last, count which groups
// of each draw's inputs changed since the draw before it and the packets the front sent, and log the table after the
// last frame (change_census.h). It changes no output. Set before the guest runs.
void set_change_census(uint64_t first_frame, uint64_t last_frame);
// Spec M18-D0's scene signature: the device's totals as the last Swap left them, published by Swap on the game thread
// for the render thread: frames presented, draws issued (every kind, as DrawCounters counts them at the call), and the
// guest bytes the recorded draws read (each draw's vertex range times its stride, plus 2 bytes an index; the same on
// every renderer). Under --d3d-discard no draw is recorded, so run_bytes stays 0 and `discarded` is set. Any thread.
struct DrawTotals {
    uint64_t frames = 0;
    uint64_t draws = 0;
    uint64_t run_bytes = 0;
    bool discarded = false;
};
DrawTotals published_draw_totals();

const std::vector<xkrnl::XdkReplacement>& replacements();

// Every entry point below is called by the game, so it takes and gives guest addresses (spec M14-D3):
//   * a pointer argument is a GuestPtr<T>: one dword, the same x86 stack argument as the pointer it stands for;
//   * a T** out-parameter is a GuestSlot, a guest dword that receives the guest address of a header in the pool (or of
//     the locked bytes, for D3DVertexBuffer_Lock);
//   * a void* that is only tested or added (LockBox's pBox, Register's pBase) is a GuestAddr.
// Each comment's RET n is the stack the arguments take (tests/xd3d8/test_replacements.cpp checks it on x86).
template <typename T>
using GuestPtr = xmem::GuestPtr<T>;
using GuestSlot = xmem::GuestPtr<xmem::GuestAddr>;

// ---- Device (device.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI Direct3D_CreateDevice(UINT Adapter, DWORD DeviceType, DWORD hFocusWindow, DWORD BehaviorFlags,
                                      GuestPtr<D3DPRESENT_PARAMETERS> pPresentationParameters,
                                      GuestSlot ppReturnedDeviceInterface);                           // RET 0x18
DWORD XBOXAPI D3DDevice_AddRef();                                                                      // RET 0
DWORD XBOXAPI D3DDevice_Release();                                                                     // RET 0
HRESULT XBOXAPI D3DDevice_Reset(GuestPtr<D3DPRESENT_PARAMETERS> pPresentationParameters);             // RET 4
HRESULT XBOXAPI D3DDevice_GetBackBuffer(INT BackBuffer, DWORD Type, GuestSlot ppBackBuffer);          // RET 0xC
HRESULT XBOXAPI D3DDevice_GetDepthStencilSurface(GuestSlot ppZStencilSurface);                        // RET 4
// Ghidra types it D3DResource_Release(void*): one function releases textures, surfaces and buffers alike, which all
// begin with a D3DResource.
DWORD XBOXAPI D3DResource_Release(GuestPtr<D3DResource> pResource);                                   // RET 4

// ---- Present and vblank (present.cpp) ----
void XBOXAPI D3DDevice_Clear(DWORD Count, GuestPtr<const D3DRECT> pRects, DWORD Flags, D3DCOLOR Color, float Z,
                             DWORD Stencil);                                                           // RET 0x18
DWORD XBOXAPI D3DDevice_Swap(DWORD Flags);                                                             // RET 4
void XBOXAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback);                          // RET 4
void XBOXAPI D3DDevice_BlockUntilVerticalBlank();                                                      // RET 0
HRESULT XBOXAPI d3d__FUN_0018D660(GuestPtr<D3DRASTER_STATUS> pRasterStatus);   // GetRasterStatus-shaped, RET 4

// ---- Resources (resources.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, DWORD Format, DWORD Pool,
                                        GuestSlot ppTexture);                                          // RET 0x1C
HRESULT XBOXAPI D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage,
                                              DWORD Format, DWORD Pool, GuestSlot ppVolumeTexture);    // RET 0x20
HRESULT XBOXAPI D3DDevice_CreateImageSurface(UINT Width, UINT Height, DWORD Format, GuestSlot ppSurface);  // 0x10
HRESULT XBOXAPI D3DDevice_CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, DWORD Pool,
                                             GuestSlot ppVertexBuffer);                                // RET 0x14
HRESULT XBOXAPI D3DDevice_CreateIndexBuffer(UINT Length, DWORD Usage, DWORD Format, DWORD Pool,
                                            GuestSlot ppIndexBuffer);                                  // RET 0x14
void XBOXAPI D3DResource_Register(GuestPtr<D3DResource> pResource, xmem::GuestAddr pBase);            // RET 8
HRESULT XBOXAPI D3DTexture_GetSurfaceLevel(GuestPtr<D3DTexture> pTexture, UINT Level,
                                           GuestSlot ppSurfaceLevel);                                  // RET 0xC
HRESULT XBOXAPI D3DTexture_LockRect(GuestPtr<D3DTexture> pTexture, UINT Level, GuestPtr<D3DLOCKED_RECT> pLockedRect,
                                    GuestPtr<const D3DRECT> pRect, DWORD Flags);                       // RET 0x14
HRESULT XBOXAPI D3DSurface_LockRect(GuestPtr<D3DSurface> pSurface, GuestPtr<D3DLOCKED_RECT> pLockedRect,
                                    GuestPtr<const D3DRECT> pRect, DWORD Flags);                       // RET 0x10
// pBox (a D3DBOX*) is only tested for NULL.
HRESULT XBOXAPI D3DVolumeTexture_LockBox(GuestPtr<D3DVolumeTexture> pVolumeTexture, UINT Level,
                                         GuestPtr<D3DLOCKED_BOX> pLockedVolume, xmem::GuestAddr pBox,
                                         DWORD Flags);                                                 // RET 0x14
// ppbData is a BYTE** slot: it receives the guest address of the locked bytes.
HRESULT XBOXAPI D3DVertexBuffer_Lock(GuestPtr<D3DVertexBuffer> pVertexBuffer, UINT OffsetToLock, UINT SizeToLock,
                                     GuestSlot ppbData, DWORD Flags);                                  // RET 0x14
HRESULT XBOXAPI D3DSurface_GetDesc(GuestPtr<D3DSurface> pSurface, GuestPtr<D3DSURFACE_DESC> pDesc);   // RET 8
HRESULT XBOXAPI Get2DSurfaceDesc(GuestPtr<D3DPixelContainer> pPixels, DWORD Level,
                                 GuestPtr<D3DSURFACE_DESC> pDesc);                                     // RET 0xC

// ---- Tiles, render targets, copies (targets.cpp) ----
void XBOXAPI D3DDevice_GetTile(DWORD Index, GuestPtr<D3DTILE> pTile);                                 // RET 8
void XBOXAPI D3DDevice_SetTile(DWORD Index, GuestPtr<const D3DTILE> pTile);                           // RET 8
HRESULT XBOXAPI D3DDevice_SetRenderTarget(GuestPtr<D3DSurface> pRenderTarget,
                                          GuestPtr<D3DSurface> pNewZStencil);                          // RET 8
HRESULT XBOXAPI D3DDevice_CopyRects(GuestPtr<D3DSurface> pSourceSurface, GuestPtr<const D3DRECT> pSourceRectsArray,
                                    UINT cRects, GuestPtr<D3DSurface> pDestinationSurface,
                                    GuestPtr<const D3DPOINT> pDestPointsArray);                        // RET 0x14

// ---- State (state.cpp). Prototypes and RET n: notes §1; shadow slots and dirty bits: notes §2.2. ----
// Every complex render-state setter is D3DDevice_SetRenderState_<Name>(DWORD Value), RET 4.
void XBOXAPI D3DDevice_SetRenderState_PSTextureModes(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_VertexBlend(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_FogColor(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_FillMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_BackFillMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_TwoSidedLighting(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_NormalizeNormals(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_ZEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_StencilEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_StencilFail(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_FrontFace(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_CullMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_TextureFactor(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_ZBias(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_LogicOp(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_EdgeAntiAlias(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleAntiAlias(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMask(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleRenderTargetMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_ShadowFunc(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_LineWidth(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_Dxt1NoiseEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_YuvEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_OcclusionCullEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_StencilCullEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_RopZCmpAlwaysRead(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_RopZRead(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_DoNotCullUncompressed(DWORD Value);
// ECX = NV2A method, EDX = value; RET 0 (notes §2.1). The only fastcall function in xd3d8.
void XFASTCALL D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value);
void XBOXAPI D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value);                      // RET 8
void XBOXAPI D3DDevice_SetTextureState_BumpEnv(DWORD Stage, DWORD Type, DWORD Value);                // RET 0xC
void XBOXAPI D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value);                        // RET 8
void XBOXAPI D3DDevice_SetTextureState_ColorKeyColor(DWORD Stage, DWORD Value);                      // RET 8
void XBOXAPI D3DDevice_SetTransform(DWORD State, GuestPtr<const D3DMATRIX> pMatrix);                // RET 8
void XBOXAPI D3DDevice_GetTransform(DWORD State, GuestPtr<D3DMATRIX> pMatrix);                      // RET 8
void XBOXAPI D3DDevice_SetMaterial(GuestPtr<const D3DMATERIAL8> pMaterial);                         // RET 4
void XBOXAPI D3DDevice_SetLight(DWORD Index, GuestPtr<const D3DLIGHT8> pLight);                     // RET 8
void XBOXAPI D3DDevice_LightEnable(DWORD Index, BOOL Enable);                                        // RET 8
void XBOXAPI D3DDevice_SetViewport(GuestPtr<const D3DVIEWPORT8> pViewport);                         // RET 4
HRESULT XBOXAPI D3DDevice_SetGammaRamp(DWORD Flags, GuestPtr<const D3DGAMMARAMP> pRamp);            // RET 8
void XBOXAPI D3DDevice_GetGammaRamp(GuestPtr<D3DGAMMARAMP> pRamp);                                  // RET 4
void XBOXAPI D3DDevice_SetTexture(DWORD Stage, GuestPtr<D3DBaseTexture> pTexture);                  // RET 8
HRESULT XBOXAPI D3DDevice_GetTexture2(DWORD Stage, GuestSlot ppTexture);                             // RET 8
void XBOXAPI D3DDevice_SetStreamSource(UINT StreamNumber, GuestPtr<D3DVertexBuffer> pStreamData,
                                       UINT Stride);                                                 // RET 0xC
void XBOXAPI D3DDevice_SetIndices(GuestPtr<D3DIndexBuffer> pIndexData, UINT BaseVertexIndex);       // RET 8
void XBOXAPI D3DDevice_SetShaderConstantMode(DWORD Mode);                                            // RET 4

// ---- Shaders (shaders.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI D3DDevice_CreateVertexShader(GuestPtr<const DWORD> pDeclaration, GuestPtr<const DWORD> pFunction,
                                             GuestPtr<DWORD> pHandle, DWORD Usage);                    // RET 0x10
void XBOXAPI D3DDevice_DeleteVertexShader(DWORD Handle);                                               // RET 4
void XBOXAPI D3DDevice_SetVertexShader(DWORD Handle);                                                  // RET 4
// pConstantData: ConstantCount registers of four floats.
void XBOXAPI D3DDevice_SetVertexShaderConstant(INT Register, GuestPtr<const float> pConstantData,
                                               DWORD ConstantCount);                                   // RET 0xC
// pPSDef: the 0xF0-byte D3DPIXELSHADERDEF.
HRESULT XBOXAPI D3DDevice_CreatePixelShader(GuestPtr<const BYTE> pPSDef, GuestPtr<DWORD> pHandle);    // RET 8
void XBOXAPI D3DDevice_DeletePixelShader(DWORD Handle);                                                // RET 4
void XBOXAPI D3DDevice_SetPixelShader(DWORD Handle);                                                   // RET 4
void XBOXAPI D3DDevice_SetPixelShaderConstant(DWORD Register, GuestPtr<const float> pConstantData,
                                              DWORD ConstantCount);                                    // RET 0xC

// ---- Draws (draws.cpp) ----
void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT StartVertex, UINT VertexCount);         // RET 0xC
void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount,
                                           GuestPtr<const uint16_t> pIndexData);                       // RET 0xC
void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount,
                                      GuestPtr<const BYTE> pVertexStreamZeroData,
                                      UINT VertexStreamZeroStride);                                    // RET 0x10
// pIndexData: 16-bit indices.
void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, GuestPtr<const uint16_t> pIndexData,
                                             GuestPtr<const BYTE> pVertexStreamZeroData,
                                             UINT VertexStreamZeroStride);                             // RET 0x14
void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType);                                                     // RET 4
void XBOXAPI D3DDevice_End();                                                                          // RET 0
void XBOXAPI D3DDevice_SetVertexData2f(INT Register, float a, float b);                               // RET 0xC
void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float a, float b, float c, float d);             // RET 0x14

}  // namespace xd3d8
