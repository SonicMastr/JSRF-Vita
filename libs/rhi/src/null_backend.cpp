#include "rhi/rhi.h"

namespace rhi {

bool NullBackend::execute(const FrameList& frame, std::string& err) {
    err = validate(frame);
    if (!err.empty()) return false;
    ++stats_.frames;
    stats_.passes += frame.pass_count();
    if (frame.pass_count() > 0) stats_.last_clear = frame.pass_clear(frame.pass_count() - 1);
    stats_.last_commands = frame.commands();
    return true;
}

std::unique_ptr<NullBackend> create_null_backend() {
    return std::make_unique<NullBackend>();
}

}  // namespace rhi
