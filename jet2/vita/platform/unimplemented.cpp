// jet2_unimplemented: the end of a run that reached something the port does not have.
#include "unimplemented.h"

#include <cstdio>
#include <cstdlib>

#include <xkrnl/log.h>

extern "C" void jet2_unimplemented(const char *name) {
    xkrnl::log(xkrnl::LogLevel::Error, "jet2: %s is not implemented", name);
    // xkrnl::log drops the line while no kernel is current (during boot), so it goes to stderr as well.
    std::fprintf(stderr, "jet2: %s is not implemented\n", name);
    std::abort();
}
