// Which vertex program registers a draw's constants already hold, so that draws sharing state do not copy them again
// (up to 3 KB a draw). host/device.cpp's registers change only through GxmSet, which counts them (s_gxmState).
#pragma once

#include <stdint.h>

namespace jet2::device {

class CopiedRegisters {
public:
    // True when registers [0, count) must be copied again, and records that they are. `mode` is the shader constant
    // mode: it decides whether 58 and 59 are the game's or the viewport's. A state of 0 never occurs.
    bool stale(uint32_t state, uint32_t count, uint32_t mode) {
        if (state == state_ && mode == mode_ && count <= count_) return false;
        state_ = state;
        count_ = count;
        mode_ = mode;
        return true;
    }

private:
    uint32_t state_ = 0, count_ = 0, mode_ = 0;
};

}  // namespace jet2::device
