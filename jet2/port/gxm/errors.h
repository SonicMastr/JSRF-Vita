// The results of libgxm, display and kernel calls that nothing else acts on: none is discarded unseen. A failure is
// counted (the render thread's line shows the count) and its call logged the first time.
#pragma once

#include <cstdint>

namespace jet2::gxm {

using ErrorLog = void (*)(void* context, const char* line);
void set_error_log(ErrorLog log, void* context);

// True when `result` is not an error (libgxm's and the system's errors are negative). `what` names the call and must
// be a string literal: its address tells the calls apart. Any thread.
bool note_result(const char* what, int result);

uint32_t failed_calls();

}  // namespace jet2::gxm
