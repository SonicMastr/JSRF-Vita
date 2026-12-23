// The frame's split entries (spec M30 section 12): D3DDevice_Swap and HostSkipDraw. Both wait for the device thread and
// run Jet2's function.
//
// `return jet2dev_...;` in a void function makes the call and returns.
#include <stdint.h>

#include "device_layer.h"
#include "device_side.h"
#include "entry_points.h"
#include "waiting_names.h"

extern "C" {

void D3DDevice_Swap(uint32_t flags) {
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    return jet2dev_D3DDevice_Swap(flags);
}

int HostSkipDraw(void) {
    jet2_calls_enter_waiting(JET2_WAITING_HostSkipDraw);
    return jet2dev_HostSkipDraw();
}

}  // extern "C"
