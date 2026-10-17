#include "gxm/m17/frame_walk.h"

namespace rhi::gxm::m17 {

bool cursor_consumed_frame(const FrameList& frame, const FrameCursor& cursor) {
    return cursor.commands == frame.commands().size() && cursor.passes == frame.pass_count() &&
           cursor.clears == frame.clears().size() && cursor.draws == frame.draws().size() &&
           cursor.creates == frame.texture_creates().size() && cursor.updates == frame.texture_updates().size() &&
           cursor.destroys == frame.texture_destroys().size();
}

}  // namespace rhi::gxm::m17
