#include "msaa.h"

#include "../profile/ab_switch.h"

namespace jet2gxm {
namespace {
// Off by default: the picture and its cost stay as they were. JET2_AB=JET2_GXM_MSAA compares both within one run.
jet2::ab::Switch msaa_switch("JET2_GXM_MSAA", false);
}  // namespace

bool msaa_wanted() { return msaa_switch.on(); }
bool msaa_possible() { return msaa_switch.can_be_on(); }

}  // namespace jet2gxm
