#pragma once
// The kernel's pool and contiguous memory as host pointers (xkrnl/host_memory.h): xdsound keeps host pointers to what
// it allocates there.
#include <xkrnl/host_memory.h>

namespace xdsound::detail {

using xkrnl::contiguous_alloc;
using xkrnl::contiguous_free;
using xkrnl::pool_alloc;
using xkrnl::pool_free;

}  // namespace xdsound::detail
