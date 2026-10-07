#include "probe_report.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "rhi/rhi.h"

namespace rhi::detail {

bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame) {
    const auto end = std::upper_bound(pending.begin(), pending.end(), frame);
    const bool due = end != pending.begin();
    pending.erase(pending.begin(), end);
    return due;
}

void report_probe(uint64_t frame, const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4],
                  const std::string& dir, const std::function<void(const std::string&)>& log) {
    const ProbeResult result = probe_image(rgba, width, height, clear_rgba);
    if (log) log(format_probe_line(frame, result, clear_rgba));
    if (dir.empty()) return;
    const std::string path = dir + "/frame_" + std::to_string(frame) + ".bmp";
    // XBGR8888 is R, G, B, X in memory: the same bytes, with the alpha ignored so the BMP is opaque. SDL only reads the
    // pixels, so dropping const is safe.
    SDL_Surface* surface = SDL_CreateSurfaceFrom(int(width), int(height), SDL_PIXELFORMAT_XBGR8888,
                                                 const_cast<uint8_t*>(rgba), int(width * 4));
    const bool saved = surface && SDL_SaveBMP(surface, path.c_str());
    if (!saved && log) log("probe frame " + std::to_string(frame) + ": cannot save " + path + ": " + SDL_GetError());
    SDL_DestroySurface(surface);
}

}  // namespace rhi::detail
