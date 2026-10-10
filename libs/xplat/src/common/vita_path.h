#pragma once
// xplat paths as PS Vita paths (spec M13 §3, M15). The Vita's file calls take '/' only and know no current folder, and
// the game's files live under ux0:data/jsrf/ (the user copies them there). So:
//   - every '\\' becomes '/';
//   - a path that starts with a device ("ux0:", "app0:", "uma0:": letters and digits, then ':') is kept as it is;
//   - any other path, relative or from '/', is put under ux0:data/jsrf/.
// Mapping a mapped path again changes nothing. Pure, so it is tested on every host (tests/xplat/test_vita_path.cpp).
#include <string>
#include <string_view>

namespace xplat {

// The folder the game's files live in on the Vita, with its trailing '/'.
inline constexpr const char kVitaDataRoot[] = "ux0:data/jsrf/";

std::string vita_path(std::string_view path);
// Device-rooted, case-folded lexical identity for Vita's FAT paths. Newlib's
// realpath is unsupported; use this to keep output files distinct from inputs.
std::string vita_path_identity(std::string_view path);

}  // namespace xplat
