// The four waiting entries of C++ linkage (spec M30-D1): each waits for the device thread and makes Jet2's call. The
// build's trampolines cover the C entries only, whose arguments they keep in registers without knowing them.
#include "device_layer.h"
#include "device_side.h"
#include "entry_points.h"
#include "waiting_names.h"

void HostSetVSync(bool on) {
    jet2_calls_enter_waiting(JET2_WAITING_HostSetVSync);
    jet2dev_HostSetVSync(on);
}

int HostMaxSamples() {
    jet2_calls_enter_waiting(JET2_WAITING_HostMaxSamples);
    return jet2dev_HostMaxSamples();
}

void HostHdrChanged() {
    jet2_calls_enter_waiting(JET2_WAITING_HostHdrChanged);
    jet2dev_HostHdrChanged();
}

void HostHdrPeakChanged() {
    jet2_calls_enter_waiting(JET2_WAITING_HostHdrPeakChanged);
    jet2dev_HostHdrPeakChanged();
}
