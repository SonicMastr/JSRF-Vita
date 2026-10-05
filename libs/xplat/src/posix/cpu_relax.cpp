// xplat_cpu_relax outside Windows (xplat.h): no spin-loop hint is implemented yet, so a spin loop simply re-checks.
#include "xplat/xplat.h"

void xplat_cpu_relax(void) {}
