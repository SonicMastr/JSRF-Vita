#include "probe_report_stand_in.h"

#include "probe_report.h"
#include "rhi/rhi.h"

namespace {
std::vector<ProbeReportCall>& calls() {
    static std::vector<ProbeReportCall> recorded;
    return recorded;
}
}  // namespace

const std::vector<ProbeReportCall>& probe_report_calls() { return calls(); }
void probe_report_reset() { calls().clear(); }

namespace rhi::detail {

void report_probe(uint64_t frame, const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4],
                  const std::string& dir, const std::function<void(const std::string&)>& log) {
    const ProbeResult result = probe_image(rgba, width, height, clear_rgba);
    if (log) log(format_probe_line(frame, result, clear_rgba));
    calls().push_back(ProbeReportCall{frame, width, height, dir, std::vector<uint8_t>(rgba, rgba + size_t(width) * height * 4)});
}

}  // namespace rhi::detail
