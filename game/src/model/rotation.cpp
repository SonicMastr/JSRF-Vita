// Two vector helpers of the emitter (model.h): the quaternion of a rotation about an axis (0x00060220) and a unit vector
// at right angles to a given one (0x0005FDB0). The x87 runs at 53-bit precision (the CRT's _controlfp(_PC_53),
// 0x0017DB1E): a value the original keeps on the x87 stack is a double here, and a dword it stores is a float.
#include "game/convert.h"
#include "game/global.h"
#include "math/math.h"
#include "model/model.h"

namespace game::model {

matrix::Quaternion* axis_angle_quaternion(matrix::Quaternion* out, float axis_x, float axis_y, float axis_z,
                                          float degrees) {
    // 0x00060223: FLD angle; FMUL 0.5 (0x001C4550); FMUL 182.04445 (0x001C4C6C); CALL _ftol. Half the angle in binary
    // angle units (65536 to a turn); only EAX is read, so the low dword of the truncation.
    const double half_turn_units = double(degrees) * double(global<float>(kHalf)) * double(global<float>(kDegreesToAngle));
    const int32_t half = int32_t(uint32_t(truncate_to_int64(half_turn_units)));
    // 0x0006023D: the cosine (0x0014C640) is w; the sine (0x0014C620) is read three times, once for each axis component,
    // and each FMUL of it with the axis component is stored as a float.
    const float w = math::cos_of(half);
    const float x = float(double(math::sin_of(half)) * double(axis_x));
    const float y = float(double(math::sin_of(half)) * double(axis_y));
    // The z product stays on the x87 stack while FST also stores it as a float: z squared multiplies the unrounded
    // product (ST0) by the stored float (0x00060270..0x00060274), where the other squares are float by float.
    const double z_exact = double(math::sin_of(half)) * double(axis_z);
    const float z = float(z_exact);
    double norm_squared = z_exact * double(z);
    norm_squared = norm_squared + double(y) * double(y);   // 0x0006027C..0x00060280
    norm_squared = norm_squared + double(x) * double(x);   // 0x00060282..0x0006028A
    norm_squared = norm_squared + double(w) * double(w);   // 0x0006028C..0x00060294
    // FSTP dword; CALL 0x0014C820 (the square root as a float); FDIVR 1.0 (0x001C4578): 1 / root, a double.
    const double inverse = double(global<float>(kOne)) / double(math::square_root(float(norm_squared)));
    out->w = float(double(w) * inverse);
    out->x = float(double(x) * inverse);
    out->y = float(double(y) * inverse);
    out->z = float(double(z) * inverse);
    return out;
}

Vector3* perpendicular_unit(Vector3* out, float x, float y, float z) {
    Vector3 v = {0.0f, 0.0f, 0.0f};   // 0x0005FDB3..0x0005FDC1: FLD 0.0 (0x001C43D0), FST to the three floats
    const double zero = double(global<float>(kZero));
    // FCOMP with 0.0; TEST AH,0x44; JNP: the branch over is taken only when the two compare equal, so a component that
    // is not 0, or is NaN, takes its case.
    if (!(double(y) == zero)) {
        // 0x0005FDD2: (1, -(x / y), 0): FDIV, then FMUL -1.0 (0x001C4574), stored as a float; the held 0.0 is the z.
        v.x = 1.0f;
        v.y = float((double(x) / double(y)) * double(global<float>(kMinusOne)));
        v.z = float(zero);
    } else if (!(double(z) == zero)) {
        // 0x0005FDFF: (1, 0, -(x / z)).
        v.x = 1.0f;
        v.y = float(zero);
        v.z = float((double(x) / double(z)) * double(global<float>(kMinusOne)));
    } else if (!(double(x) == zero)) {
        // 0x0005FE2C: (y / x times -0.0 (0x001CAFF8, whose sign makes the zero's), 1, 0). The multiplier is -0.0 and not
        // -1.0 here; the original's value is kept.
        v.x = float((double(y) / double(x)) * double(global<float>(kNegativeZero)));
        v.y = 1.0f;
        v.z = float(zero);
    }
    // 0x0005FE4E: normalise in place (0x0014C410), then store the three dwords. The original returns `out` in EAX.
    math::normalize(&v, &v);
    out->x = v.x;
    out->y = v.y;
    out->z = v.z;
    return out;
}

}  // namespace game::model
