// Who had each core, once a second (env JET2_CORE_LOAD=1): the port's threads by name, the core's idle time, and the
// rest, which is the system's and the threads nobody named here. For a thread that is kept off its core: the fourth
// core is the system's own, so its threads run there above ours. core_load_vita.cpp; a run without the switch only
// notes the threads' ids.
#pragma once

namespace jet2::profile {

// A thread of the port's, from whoever made it. The name stays the caller's (a constant).
void core_load_thread(int id, const char* name);

// Reads the switch and starts the report's thread. Also env JET2_CORE_HOG=<percent>@<second>: from that second of the
// run on, a thread above ours takes that much of the fourth core, as the system's threads can at any time.
void core_load_start();

}  // namespace jet2::profile
