// The shim project cannot link SDL, which rhi::detail::report_probe uses to save the probe's BMP. probe_report_stand_in.cpp
// replaces it: it logs the same probe line (probe_image and format_probe_line are the real ones) and remembers the
// directory it was asked to save to, so a test can check what the renderer passed.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct ProbeReportCall {
    uint64_t frame = 0;
    uint32_t width = 0, height = 0;
    std::string directory;
    std::vector<uint8_t> rgba;   // a copy of the image handed over
};
const std::vector<ProbeReportCall>& probe_report_calls();
void probe_report_reset();
