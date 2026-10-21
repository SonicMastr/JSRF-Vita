// Key-frame track sampling (model.h): 0x0005DC90. The x87 runs at 53-bit precision (the CRT's _controlfp(_PC_53),
// 0x0017DB1E), so every value the original keeps on the x87 stack is a double here, and the float it stores with FSTP
// dword is a float.
#include "game/global.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "model/model.h"

namespace game::model {
namespace {

// The key time `time` lies after `base`, as the original converts it: SUB; TEST EAX,EAX; FILD of the dword; FADD the
// float 2^32 (0x001C4558) when it was negative (JGE not taken). The subtraction wraps, so times are unsigned distances.
double elapsed_since(int32_t time, int32_t base) {
    const int32_t distance = int32_t(uint32_t(time) - uint32_t(base));
    double value = double(distance);
    if (distance < 0) value += double(global<float>(kUnsignedBias));
    return value;
}

// The search every track makes (0x0005DCBB.., 0x0005DD53.., 0x0005DDEB.., 0x0005DE99..): from the last key down, while
// the key's elapsed time is not at or before `time` (FCOMP; TEST AH,0x41; JNP leaves the loop on below or equal, so
// above and unordered go on). A NaN `time` never leaves it and reads memory below the track until it stops the game, as
// the original does; there is no lower bound.
template <typename Key>
int32_t last_key_at_or_before(const Key* keys, int32_t count, float time) {
    const int32_t base = keys[0].time;
    int32_t index = count - 1;
    while (!(elapsed_since(keys[index].time, base) <= double(time))) --index;
    return index;
}

// FSUBR: the time since the key at `index`, t - elapsed, in a double.
template <typename Key>
double time_since_key(const Key* keys, int32_t index, float time) {
    return double(time) - elapsed_since(keys[index].time, keys[0].time);
}

// One vector track: the key's vector (the last key's alone), or the blend of it and the next key's by the time since
// it (0x0014C8B0: (b - a) * t + a on floats, t the double rounded to a float by FSTP dword), moved by the current
// matrix into `out` (0x001BAB20).
void sample_vector_track(const VectorKey* keys, int32_t count, float time, Vector3* out) {
    const int32_t last = count - 1;
    const int32_t index = last_key_at_or_before(keys, count, time);
    if (index == last) {
        matrix::transform_point(out, &keys[index].value);
        return;
    }
    const float fraction = float(time_since_key(keys, index, time));
    Vector3 blended;
    math::lerp(&blended, &keys[index].value, &keys[index + 1].value, fraction);
    matrix::transform_point(out, &blended);
}

// One angle track: the key's angle (the last key's alone), or the angle toward the next key's by the time since it.
// The difference between the keys' angles is taken the short way round (the compares with +-0x8000 on the 32-bit
// difference), times the time since the key, plus the key's angle, rounded to a float (FSTP dword) and then to an
// integer (0x0014C690, CVTSS2SI).
int32_t sample_angle_track(const AngleKey* keys, int32_t count, float time) {
    const int32_t last = count - 1;
    const int32_t index = last_key_at_or_before(keys, count, time);
    if (index == last) return keys[index].angle;
    const double since = time_since_key(keys, index, time);
    int32_t difference = int32_t(uint32_t(keys[index + 1].angle) - uint32_t(keys[index].angle));
    if (difference > 0x8000)
        difference = int32_t(uint32_t(difference) - 0x10000u);
    else if (difference < -0x8000)
        difference = int32_t(uint32_t(difference) + 0x10000u);
    // FILD difference; FMUL ST(1) (the time since the key); FIADD the key's angle; FSTP dword.
    const float angle = float(double(difference) * since + double(keys[index].angle));
    return math::round_float(angle);
}

}  // namespace

void sample_tracks(const Pose* source, const xmem::GuestPtr<TrackSet>* tracks, float time, Pose* out) {
    // REP MOVSD of 16 dwords, forward: the same bytes a forward loop copies when the two overlap.
    {
        const uint32_t* from = reinterpret_cast<const uint32_t*>(source);
        uint32_t* to = reinterpret_cast<uint32_t*>(out);
        for (int i = 0; i < 16; ++i) to[i] = from[i];
    }
    const TrackSet* set = tracks->get();
    if (const VectorKey* keys = set->vector_keys[0].get())
        sample_vector_track(keys, set->vector_counts[0], time, &out->vector_a);
    if (const VectorKey* keys = set->vector_keys[1].get())
        sample_vector_track(keys, set->vector_counts[1], time, &out->vector_b);
    if (const AngleKey* keys = set->angle_keys[0].get()) out->angle_a = sample_angle_track(keys, set->angle_counts[0], time);
    if (const AngleKey* keys = set->angle_keys[1].get()) out->angle_b = sample_angle_track(keys, set->angle_counts[1], time);
}

}  // namespace game::model
