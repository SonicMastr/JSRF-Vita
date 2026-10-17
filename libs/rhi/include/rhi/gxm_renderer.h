#pragma once
// The M17 native libgxm renderer (spec M17-D0, D2; plan Tasks 26 and 31). PS Vita only: `--renderer gxm`.
//
// Declared by plan Task 26 so the host can name it; defined by Task 31 (libs/rhi/src/gxm/m17/vita/renderer_vita.cpp),
// which ties the device (Task 26), display (Task 27), textures (Task 28), scenes (Task 29) and draws (Task 30) together.
// Until Task 31 lands nothing defines it, and nothing may call it.
#include <memory>
#include <string>

#include <rhi/rhi.h>

namespace rhi {

// Creates the renderer: the offline program bank is read and checked before sceGxmInitialize (spec M17-D11), then libgxm
// is brought up and every GPU pool held (M17-D3). nullptr with `err` set when the bank is absent or refused, or libgxm
// cannot be initialized; a failure after sceGxmInitialize is an error, never a fallback. `window` is only the event
// pump's. Create, use and destroy the renderer on the render thread: it owns the one libgxm immediate context (M17-D2).
std::unique_ptr<Backend> create_gxm_renderer(xplat_window* window, const GpuOptions& options, std::string& err);

}  // namespace rhi
