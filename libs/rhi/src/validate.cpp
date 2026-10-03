#include "rhi/rhi.h"

namespace rhi {

std::string validate(const FrameList& frame) {
    const std::vector<Command>& c = frame.commands();
    if (c.empty() || c.front() != Command::BeginFrame) return "a frame must start with BeginFrame";
    bool in_pass = false;
    bool presented = false;
    for (size_t i = 1; i < c.size(); ++i) {
        if (presented) return c[i] == Command::Present ? "more than one Present" : "a command after Present";
        switch (c[i]) {
            case Command::BeginFrame: return "BeginFrame after the start";
            case Command::BeginPass:
                if (in_pass) return "BeginPass inside a pass";
                in_pass = true;
                break;
            case Command::EndPass:
                if (!in_pass) return "EndPass without BeginPass";
                in_pass = false;
                break;
            case Command::Present:
                if (in_pass) return "Present inside a pass";
                presented = true;
                break;
        }
    }
    if (!presented) return "a frame must end with Present";
    return {};
}

}  // namespace rhi
