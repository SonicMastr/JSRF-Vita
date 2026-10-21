#pragma once
// Guest memory for the model area's tests (game/src/model/): the constants the emitter code reads from the XBE's data
// (0x001C4xxx, 0x001CAxxx, 0x001CBxxx), the angle table the sine and cosine read, and an emitter with room for a few
// particles, their pointer array and the particles' offsets.
#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "math/math.h"
#include "model/model.h"

namespace test_support {

class ModelFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kTable = 0x00266000;       // the angle table: 4,096 (sin, cos) pairs, 32 KB
    static constexpr xmem::GuestAddr kEmitter = 0x00290000;     // 0x1600 bytes
    static constexpr xmem::GuestAddr kParticleArray = 0x00292000;
    static constexpr xmem::GuestAddr kParticles = 0x00293000;   // particle n at kParticles + n * 0x100
    static constexpr xmem::GuestAddr kOffsets = 0x00296000;     // three floats a particle
    static constexpr xmem::GuestAddr kSpare = 0x00298000;       // 0x8000 bytes for a test's own data

    ModelFixture() : GuestMemory(0x001C0000, 0x002A0000) {
        namespace md = game::model;
        at<float>(md::kZero) = 0.0f;
        at<float>(md::kHalf) = 0.5f;
        at<float>(md::kOne) = 1.0f;
        at<float>(md::kMinusOne) = -1.0f;
        at<float>(md::kUnsignedBias) = 4294967296.0f;
        at<float>(md::kDegreesToAngle) = 182.04444885253906f;
        at<float>(md::kNegativeZero) = -0.0f;
        at<float>(md::kNinety) = 90.0f;
        at<uint32_t>(game::math::kAngleTable) = kTable;
        emitter().particles = xmem::GuestPtr<xmem::GuestPtr<game::model::Particle>>::at(kParticleArray);
        emitter().offsets = xmem::GuestPtr<float>::at(kOffsets);
    }

    game::model::Emitter& emitter() { return at<game::model::Emitter>(kEmitter); }
    // Particle `n`: the pointer array slot points at it.
    game::model::Particle& particle(uint32_t n) {
        at<uint32_t>(kParticleArray + 4 * n) = kParticles + n * 0x100;
        return at<game::model::Particle>(kParticles + n * 0x100);
    }
    // The table entry a binary angle selects ((angle >> 4) & 0xFFF): (sin, cos).
    void set_angle(int32_t angle, float sin, float cos) {
        const xmem::GuestAddr entry = kTable + ((uint32_t(angle) >> 4) & 0xFFF) * 8;
        at<float>(entry) = sin;
        at<float>(entry + 4) = cos;
    }
};

inline uint32_t bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace test_support
