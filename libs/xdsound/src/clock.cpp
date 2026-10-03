#include "clock.h"

#include <xkrnl/functions.h>

namespace xdsound::detail {
namespace {
uint64_t kernel_clock() { return xkrnl::KeQueryInterruptTime(); }
Clock g_clock = &kernel_clock;
}  // namespace

void set_clock(Clock clock) { g_clock = clock ? clock : &kernel_clock; }
uint64_t now() { return g_clock(); }
}  // namespace xdsound::detail
