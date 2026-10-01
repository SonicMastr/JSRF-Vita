#pragma once
#include <string>

#include "loader/va_span.h"
#include "xbe/xbe.h"

namespace host::loader {

// Copies every section's raw data to its virtual address in `dest` and zero-fills
// [raw_size, virtual_size). All sections are mapped, preload or not (spec §6.2 step 2).
bool map_sections(const xbe::Image& img, VaSpan dest, std::string& err);

}  // namespace host::loader
