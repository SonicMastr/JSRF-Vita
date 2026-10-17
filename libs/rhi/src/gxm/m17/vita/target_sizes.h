#pragma once
// Render targets by size on the device (spec M17-D3; plan Task 29). Vita only.
//
// libgxm draws a scene against a SceGxmRenderTarget, which depends only on the surface's size (and MSAA mode, always none
// here). The renderer therefore keeps one render target per (width, height) and shares it between the back buffer, the
// present and every RHI colour target of that size (Device::sizes, device.h). The two sizes the game needs from the first
// frame (640x480 and 960x544) and every size the census records are created before the guest block's threads start;
// create_target_size() is the one function that creates a size, so Task 26 creates the start sizes with it and the
// renderer creates a size it meets later with it as well, once, outside the per-draw path (M17-D3).
//
// Each size owns one driver memblock: USER_MAIN_PHYCONT_NC_RW, never mapped (libgxm refuses a mapped one,
// SceGxmRenderTargetParams::driverMemBlock in gxm/render_target.h), sized by sceGxmGetRenderTargetMemSize and rounded up
// to the 1 MiB granule of contiguous memory (sysmem). Device teardown (Task 26) destroys the render target, then frees
// the memblock, for every entry of Device::sizes.
#include <cstdint>
#include <functional>
#include <string>

#include "gxm/m17/statistics.h"
#include "gxm/m17/vita/device.h"

namespace rhi::gxm::m17::vita {

// SCE_GXM_MAX_RENDER_TARGETS (Sony's gxm/defs.h): render target objects a process may hold. VitaSDK's headers do not
// declare it. One TargetSize is one object.
constexpr uint32_t kMaxRenderTargets = 48;
// SCE_GXM_MAX_SCENES_PER_RENDERTARGET: the range of SceGxmRenderTargetParams::scenesPerFrame is [1, 8] (render_target.h).
constexpr uint32_t kMaxScenesPerFrame = 8;
// scenesPerFrame for a size the census did not record: the census maximum on the four routes is 2 scenes per target per
// frame (notes/2026-10-17-m17-gxm-spikes.md, "Provisional M17-D3 sizes").
constexpr uint32_t kLateSizeScenesPerFrame = 2;
// Contiguous memblocks are allocated in 1 MiB units (sysmem; spec M17-D3).
constexpr uint32_t kContiguousGranule = 1u << 20;
// SceGxmRenderTargetParams::width and height are 16 bits, and libgxm accepts up to 4096 (the shim checks the same).
constexpr uint32_t kMaxTargetExtent = 4096;

// Where a line the renderer logs goes. The default writes to stderr; Task 31 passes the host's log.
using LogFn = std::function<void(const std::string&)>;
void log_to_stderr(const std::string& line);

// The index in device.sizes of the size (width, height), or -1. Indices, not pointers, stay valid when a later
// create_target_size() grows the vector.
int find_target_size(const Device& device, uint32_t width, uint32_t height);

// Creates the render target of (width, height) with `scenes_per_frame` scenes (clamped to 1..kMaxScenesPerFrame) and
// appends it to device.sizes, unless that size exists already (then it succeeds and changes nothing). It checks, in this
// order, and names the size in every error:
//   1. the extent (1..4096);
//   2. the 48-object limit;
//   3. the budget: sceGxmGetRenderTargetMemSize against the contiguous memory still free (sceKernelGetFreeMemorySize);
// then allocates the unmapped driver memblock and calls sceGxmCreateRenderTarget. A memblock allocated for a target that
// then fails to create is freed again. Logs "gxm target size WxH: ..." on success.
bool create_target_size(Device& device, uint32_t width, uint32_t height, uint32_t scenes_per_frame, const LogFn& log,
                        std::string& err);
// The same with kLateSizeScenesPerFrame and the stderr log, for a size first seen after start.
bool create_target_size(Device& device, uint32_t width, uint32_t height, std::string& err);

// ---- scenesPerFrame (M17-D3): ONE counter per size, ONE reset, ONE overflow statistic ----
//
// A frame starts: every size's scenes_this_frame restarts at zero. SceneRunner::begin_frame calls this; nothing else resets
// the counts (not the present), so a frame that has no present is counted correctly too.
void reset_scene_counts(Device& device);
// A scene is begun on `size` (a pass's, or the present's): it counts against the size's scenesPerFrame. Returns true when it
// is beyond the limit, after adding it to BackendStats::scenes_per_frame_overflows, the one overflow statistic
// ("GXM targets: scenes-per-frame overflows"). The scene is still begun: libgxm only makes the CPU wait in sceGxmBeginScene.
bool count_scene(TargetSize& size, BackendStats& stats);

}  // namespace rhi::gxm::m17::vita
