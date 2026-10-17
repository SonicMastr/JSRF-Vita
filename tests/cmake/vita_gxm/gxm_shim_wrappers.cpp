// The libgxm recording shim: the extern "C" entry points the M17 Vita core links against (plan Task 25).
// gxm_shim_wrappers.inc is generated from shim_api.txt; each wrapper records the call, applies an injected failure and
// then runs the behaviour in gxm_shim_*.cpp.
#include "gxm_shim_internal.h"

#include <cstdint>

#include "gxm_shim_wrappers.inc"
