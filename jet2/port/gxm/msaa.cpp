#include "msaa.h"

#include "../profile/ab_switch.h"

namespace jet2gxm {
namespace {
jet2::ab::Switch msaa_switch("JET2_GXM_MSAA");
}  // namespace

bool msaa_wanted() { return msaa_switch.on(); }

}  // namespace jet2gxm
