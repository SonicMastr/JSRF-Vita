// Address-keyed waiting ("parking lot"), which the critical sections, SRW locks, condition variables and overlapped
// results use: their state fits in the caller's own structure, so none needs a kernel object to be created or freed.
#pragma once

#include <stdint.h>

namespace jet2 {

// Blocks until unpark_one/all of this address, or for timeout_us. validate() is run under the lock first: when it
// returns false (the state changed), the call returns at once. Returns false only when the time ran out.
bool park(const void* address, bool (*validate)(const void* context), const void* context, uint64_t timeout_us);
void unpark_one(const void* address);
void unpark_all(const void* address);

}  // namespace jet2
