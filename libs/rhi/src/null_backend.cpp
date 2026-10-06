#include "rhi/rhi.h"
#include "texture_table.h"

namespace rhi {

bool NullBackend::execute(const FrameList& frame, std::string& err) {
    err = validate(frame);
    if (!err.empty()) return false;
    err = detail::apply_texture_commands(frame, textures_);
    if (!err.empty()) return false;
    ++stats_.frames;
    stats_.passes += frame.pass_count();
    if (frame.pass_count() > 0) stats_.last_clear = frame.pass_clear(frame.pass_count() - 1);
    stats_.last_commands = frame.commands();
    stats_.draws += frame.draws().size();
    stats_.clears += frame.clears().size();
    stats_.texture_uploads += frame.texture_updates().size();
    stats_.textures_alive = textures_.alive.size();
    stats_.last_draws = frame.draws();
    stats_.last_pass_targets.clear();
    for (size_t p = 0; p < frame.pass_count(); ++p) stats_.last_pass_targets.push_back(frame.pass_target(p));
    return true;
}

std::unique_ptr<NullBackend> create_null_backend() {
    return std::make_unique<NullBackend>();
}

}  // namespace rhi
