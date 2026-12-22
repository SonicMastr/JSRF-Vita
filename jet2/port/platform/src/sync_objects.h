// Events, semaphores, mutexes and waitable timers.
#pragma once

#include "thread_object.h"

namespace jet2 {

// A thread ended: every mutex it still owns is released as abandoned.
void abandon_mutexes(ThreadObject& thread);

}  // namespace jet2
