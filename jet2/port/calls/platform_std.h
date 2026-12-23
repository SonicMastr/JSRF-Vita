// The engine's platform on a PC, for the tests.
#pragma once

#include "platform.h"

namespace jet2::calls {

class StdPlatform : public Platform {
public:
    StackBounds current_stack() override;
    void log(const char* line) override;   // to stderr
};

}  // namespace jet2::calls
