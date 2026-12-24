// M52 step 0's count on the Vita: the switch (env JET2_M52_COUNT=1, read at the first frame), the clock and the log.
// Only the game thread calls these: every count is made in the game's own update and draw code.
#include <stdlib.h>

#include <psp2/kernel/processmgr.h>

#include "host.h"
#include "m52_count.h"

int jet2_m52_on = 0;

namespace {

jet2::profile::M52Count count;

void print(const char * line, void *) { HostLog("%s", line); }

}  // namespace

extern "C" {

void jet2_m52_system(int kind, uint32_t particles, uint32_t draws) { count.system(kind, particles, draws); }
void jet2_m52_mesh_system(const Jet2M52Shape * shape) { count.mesh_system(*shape); }
void jet2_m52_mesh_particle(int outside, int lit, uint32_t draws) { count.mesh_particle(outside != 0, lit != 0, draws); }
void jet2_m52_listed(int list, const void * model, uint32_t draws) { count.listed(list, model, draws); }

void jet2_m52_frame(void) {
    static bool looked;
    if (!looked) {
        looked = true;
        const char * wanted = getenv("JET2_M52_COUNT");
        jet2_m52_on = wanted && atoi(wanted);
        if (jet2_m52_on) HostLog("m52: counting particles and listed objects");
    }
    if (jet2_m52_on) count.end_frame(sceKernelGetProcessTimeLow(), print, nullptr);
}

}  // extern "C"
