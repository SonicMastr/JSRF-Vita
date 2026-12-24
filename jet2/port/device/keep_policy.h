// When meshes are kept in the renderer's geometry pool, and when unused ones are let go (Jet2's GeometryFrame and Watch,
// host/device.cpp). Jet2 looks every 512 frames, since a PC's video memory does not run out. The Vita's pool is 32 MiB
// (gxm/memory.h), and a change of stage can fill what is left of it between two looks. Every mesh not kept yet was then
// converted, hashed, staged and refused again at each draw, up to 512 frames long. So a refusal ends the keeping for a
// few frames, and what was not drawn for a second is let go at the next one.
#pragma once

#include <stddef.h>

namespace jet2::device {

class KeepPolicy {
public:
    static constexpr unsigned kLookFrames = 512;             // Jet2's
    static constexpr unsigned kLongAge = 8192;               // frames undrawn before a mesh goes, with room left (Jet2's)
    static constexpr unsigned kShortAge = 64;                // and with little left
    static constexpr size_t kLittleRoom = size_t(24) << 20;  // the bytes kept from which little is left, as Jet2 counts them
    // What a look lets go is free only once the GPU is done with the frames that drew it (GpuArena::retire), at most
    // the frame slots' three (kFrameSlotCount) and the one being drawn.
    static constexpr unsigned kHoldFrames = 8;

    // The pool had no room for a mesh in this frame.
    void refused(unsigned frame) {
        look_ = true;
        hold_until_ = frame + kHoldFrames;
    }

    bool may_keep(unsigned frame) const { return int(frame - hold_until_) >= 0; }

    // At the start of a frame: the frames a mesh may be undrawn and stay, or 0 when none is to be let go now.
    unsigned age_to_drop(unsigned frame, size_t bytes_kept) {
        const bool look = look_;
        look_ = false;
        if (look) return kShortAge;
        if (frame % kLookFrames) return 0;
        return bytes_kept > kLittleRoom ? kShortAge : kLongAge;
    }

private:
    bool look_ = false;
    unsigned hold_until_ = 0;
};

}  // namespace jet2::device
