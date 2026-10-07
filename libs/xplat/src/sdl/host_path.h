#pragma once
// The path the platform's file calls take for an xplat path (xplat.h: UTF-8, '/' or '\\'). The SDL3 file backend
// passes every path through it.
#include <string>

namespace xplat_sdl {

// The path itself on a desktop, whose file calls take either separator. On the PS Vita, the Vita's form of it:
// forward slashes, and a path without a device put under ux0:data/jsrf/ (common/vita_path.h; spec M13 §3).
std::string host_path(const char* path);

}  // namespace xplat_sdl
