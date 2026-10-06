#include "spatial.h"

#include <algorithm>
#include <cmath>

namespace xdsound::detail {
namespace {

Vector3 minus(const Vector3& a, const Vector3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
float dot(const Vector3& a, const Vector3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vector3 cross(const Vector3& a, const Vector3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// The listener's right axis, top x front (DirectSound's left-handed frame: +x right of +z ahead with +y up). The
// game's vectors need not be unit or orthogonal; a degenerate pair falls back to +x.
Vector3 right_axis(const Listener3d& l) {
    const Vector3 r = cross(l.top, l.front);
    const float length = std::sqrt(dot(r, r));
    if (length == 0.0f) return {1.0f, 0.0f, 0.0f};
    return {r.x / length, r.y / length, r.z / length};
}

}  // namespace

StereoGain spatialize(const Source3d& source, const Listener3d& listener) {
    if (source.mode == kMode3dDisable) return {};
    // The source relative to the listener, and its component along the listener's right.
    const bool head_relative = source.mode == kMode3dHeadRelative;
    const Vector3 relative = head_relative ? source.position : minus(source.position, listener.position);
    const float x = head_relative ? relative.x : dot(relative, right_axis(listener));
    const float distance = std::sqrt(dot(relative, relative));

    const float min_distance = std::max(source.min_distance, 1e-6f);
    const float clamped = std::clamp(distance, min_distance, std::max(source.max_distance, min_distance));
    const float level = std::pow(min_distance / clamped, source.rolloff * listener.rolloff);

    const float balance = distance > 0.0f ? std::clamp(x / distance, -1.0f, 1.0f) : 0.0f;
    StereoGain g;
    g.left = level * (balance > 0.0f ? 1.0f - balance : 1.0f);
    g.right = level * (balance < 0.0f ? 1.0f + balance : 1.0f);
    return g;
}

}  // namespace xdsound::detail
