// M52 step 1 on the Vita: the switch, and whether the shader bank holds a particle program (particle_batch_game.h).
#include <string>

#include <windows.h>

#include "host.h"
#include "xd3d.h"

#include "../profile/ab_switch.h"

extern "C" int jet2_gxm_vertex_banked(const char * source, uint32_t length, uint32_t attributes);   // gxm/gpu_gxm.cpp

namespace {

jet2::ab::Switch particle_batch("JET2_M52_BATCH");

}  // namespace

extern "C" {

int jet2_m52_batch_on(void) { return particle_batch.on(); }

// `program`: the header word, then four words an instruction, as the game gives CreateVertexShader.
int jet2_batch_banked(const uint32_t * program, uint32_t attributes) {
    const std::string source = ProgramVertexSource(reinterpret_cast<const DWORD *>(program + 1), program[0] >> 16,
                                                   static_cast<uint16_t>(attributes));
    const int banked = jet2_gxm_vertex_banked(source.data(), static_cast<uint32_t>(source.size()), attributes);
    HostLog("m52: a particle program is %s the shader bank (attributes %x)", banked ? "in" : "NOT in",
            static_cast<unsigned>(attributes));
    return banked;
}

void jet2_batch_refused(unsigned why) {
    static unsigned said;
    if (said & (1u << why)) return;
    said |= 1u << why;
    static const char * const reasons[] = {"", "not a plain Progress", "the mesh", "the part", "the vertex format",
                                           "no program in the shader bank", "a corner on another bone"};
    HostLog("m52: a particle system takes the game's path: %s", reasons[why]);
}

}  // extern "C"
