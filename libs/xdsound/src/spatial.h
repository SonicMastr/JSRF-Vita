#pragma once
// The 3D model of spec M6-D6: distance attenuation and a stereo balance from the listener's frame. The structures
// are the XDK's, sized as the game passes them (0x0016D636 copies 0x4C bytes of DS3DBUFFER, 0x0016D44A 0x40 bytes of
// DS3DLISTENER; both check dwSize first).
#include <cstdint>

namespace xdsound::detail {

struct Vector3 {
    float x = 0, y = 0, z = 0;
};

// DS3DMODE_* (SetMode, DS3DBUFFER::dwMode).
constexpr uint32_t kMode3dNormal = 0, kMode3dHeadRelative = 1, kMode3dDisable = 2;

// DS3DBUFFER, 0x4C bytes: the Xbox form, with the per-buffer distance, rolloff and doppler factors at the end.
struct Ds3dBuffer {
    uint32_t dwSize;
    Vector3 vPosition;
    Vector3 vVelocity;
    uint32_t dwInsideConeAngle;
    uint32_t dwOutsideConeAngle;
    Vector3 vConeOrientation;
    int32_t lConeOutsideVolume;
    float flMinDistance;
    float flMaxDistance;
    uint32_t dwMode;
    float flDistanceFactor;
    float flRolloffFactor;
    float flDopplerFactor;
};
static_assert(sizeof(Ds3dBuffer) == 0x4C, "the size 0x0016D64C checks");

// DS3DLISTENER, 0x40 bytes.
struct Ds3dListener {
    uint32_t dwSize;
    Vector3 vPosition;
    Vector3 vVelocity;
    Vector3 vOrientFront;
    Vector3 vOrientTop;
    float flDistanceFactor;
    float flRolloffFactor;
    float flDopplerFactor;
};
static_assert(sizeof(Ds3dListener) == 0x40, "the size 0x0016D460 checks");

// What the model reads: a source and the listener, with the DirectSound defaults.
struct Source3d {
    Vector3 position;
    float min_distance = 1.0f;          // DS3D_DEFAULTMINDISTANCE
    float max_distance = 1000000000.0f; // DS3D_DEFAULTMAXDISTANCE
    float rolloff = 1.0f;               // the buffer's flRolloffFactor
    uint32_t mode = kMode3dNormal;
};
struct Listener3d {
    Vector3 position;
    Vector3 front{0.0f, 0.0f, 1.0f};    // DirectSound's default orientation: +z ahead, +y up, +x right
    Vector3 top{0.0f, 1.0f, 0.0f};
    float rolloff = 1.0f;               // the listener's flRolloffFactor
};

struct StereoGain {
    float left = 1.0f, right = 1.0f;
};

// The gains a source gets from its place relative to the listener:
// - DISABLE: (1, 1), no 3D processing;
// - attenuation (minDist / clamp(d, minDist, maxDist))^(source rolloff x listener rolloff), so 1 inside minDist and
//   constant past maxDist (each doubling of distance is -6 dB at rolloff 1);
// - a balance from x / d, the source's direction along the listener's right axis (top x front; a HEADRELATIVE
//   position is already in the listener's frame): the far channel is scaled by 1 - |x / d|, the near one stays 1, so a
//   source ahead plays at the same level as a 2D voice.
StereoGain spatialize(const Source3d& source, const Listener3d& listener);

}  // namespace xdsound::detail
