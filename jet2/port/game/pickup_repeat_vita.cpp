// M73 on the Vita: the pickups' decision (pickup_repeat.h) over the calls layer (calls/repeat.h), its switch
// (JET2_M73_REPEAT), the check mode (JET2_M73_CHECK=1: every object that would be played again is made in full and
// compared) and the count line, once a second (JET2_M73_COUNT=1, or with the check). Game thread only.
#include <psp2/kernel/processmgr.h>

#include <stdlib.h>
#include <string.h>

#include <windows.h>

#include "../calls/repeat.h"
#include "../profile/ab_switch.h"
#include "host.h"
#include "pickup_repeat.h"

namespace {

jet2::ab::Switch s_switch("JET2_M73_REPEAT");

// The calls layer's functions, as the decision names them.
struct Calls {
    int repeat_ready() { return jet2_calls_repeat_ready(); }
    void keep_begin(int compare) { jet2_calls_keep_begin(compare); }
    int keep_end(const float* world, uint32_t count, int compare) { return jet2_calls_keep_end(world, count, compare); }
    int repeat(const float* world, uint32_t count) { return jet2_calls_repeat(world, count); }
    int would(const float* world, uint32_t count) { return jet2_calls_repeat_would(world, count); }
    uint32_t differing() { return jet2_calls_repeat_differing(); }
};

Calls s_calls;
jet2::pickup::Decision<Calls> s_decision(s_calls);

bool env_on(const char* name) {
    const char* value = getenv(name);
    return value != nullptr && strcmp(value, "0") != 0;
}

struct Modes {
    bool check, count;
};

const Modes& modes() {
    static const Modes modes = [] {
        const bool check = env_on("JET2_M73_CHECK");
        return Modes{check, check || env_on("JET2_M73_COUNT")};
    }();
    return modes;
}

bool s_repeating;   // the switch, read at each list: it holds for the list

void log_line_once_a_second() {
    static uint64_t next_us;
    const uint64_t now_us = sceKernelGetProcessTimeWide();   // System_Internals_Guide.md, line 5928
    if (now_us < next_us) return;
    next_us = now_us + 1000000;
    char line[256];
    s_decision.line(line, sizeof line);
    HostLog("%s", line);
}

}  // namespace

extern "C" {

int jet2_pickup_on(void) { return s_switch.on() || modes().count; }

void jet2_pickup_list_begin(void) {
    s_repeating = s_switch.on();
    if (modes().count) log_line_once_a_second();   // the numbers of the lists before this one
    s_decision.list_begin();
}

void jet2_pickup_other(void) { s_decision.other(); }

int jet2_pickup_plan(const Jet2PickupObject* object, Jet2PickupCounts* repeated) {
    if (!s_repeating) {   // counting only: the object is counted as one of another kind and drawn
        s_decision.other();
        return JET2_PICKUP_DRAW;
    }
    return s_decision.plan(*object, modes().check, repeated);
}

void jet2_pickup_drawn(int plan, const Jet2PickupObject* object, const Jet2PickupCounts* made) {
    s_decision.drawn(plan, *object, *made);
}

}  // extern "C"
