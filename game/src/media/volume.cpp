// 0x0004A6F0: whether a point is inside a volume bounded by six planes. It is outside S1 (35 other call sites), and
// update_probes needs it.
#include "math/math.h"
#include "media/media.h"

namespace game::media {

// For each plane i: d = plane_points[i] - point (math::subtract, 0x0014C4C0: ECX the local, EDX the plane point, the
// point on the stack), then the x87 dot product d . plane_normals[i] (math::dot, 0x0014C800), left unrounded in ST0 and
// compared with 0.0f (FCOMP [0x001C43D0]; FNSTSW AX; TEST AH,5; JNP). JNP is taken when exactly one of C0 and C2 is
// set, which FCOM does only for "less" (C0); unordered sets C0, C2 and C3, so a NaN keeps the loop going. A point is
// outside when any plane's dot product is below 0.
uint32_t point_in_volume(const Vector3* point, const Volume* volume) {
    for (int i = 0; i < 6; ++i) {
        Vector3 d;
        math::subtract(&d, &volume->plane_points[i], point);
        if (math::dot(&d, &volume->plane_normals[i]) < 0.0) return 0;
    }
    return 1;
}

}  // namespace game::media
