#pragma once
// How the kernel creates its host threads and sets their priorities (spec M18-D5; xkrnl/thread_layout.h): through the
// host's placement policy when there is one, else as before M18.
#include <xplat/xplat.h>

#include <cstddef>

#include "xkrnl/thread_layout.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// Xbox base-priority increments mapped onto the host's four levels, as before M18 (the desktop level of a policy's
// placement too, by host_common/thread_layout.cpp).
xplat_priority host_priority(LONG increment);

// Whether the host gave the kernel a placement policy.
bool has_placement_policy();

// The role of a guest thread with this start routine: Game for the policy's game start routine, else Guest.
HostThreadRole role_of_start(PKSTART_ROUTINE start_routine);

// Creates one of the kernel's host threads: placed by the policy for `role` at `increment`, or, with no policy,
// xplat_thread_create (the creator's priority, every CPU).
xplat_thread* create_host_thread(xplat_thread_fn fn, void* arg, size_t stack_bytes, const char* name,
                                 HostThreadRole role, LONG increment);

// Sets the calling thread's host priority for `role` at `increment`: the policy's placement, or with no policy the
// level host_priority gives. 1 on success.
int set_own_host_priority(HostThreadRole role, LONG increment);

}  // namespace xkrnl::detail
