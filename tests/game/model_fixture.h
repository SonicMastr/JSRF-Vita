#pragma once
// Guest memory for the model area's tests (game/src/model/): the constants the emitter code reads from the XBE's data
// (0x001C4xxx, 0x001CAxxx, 0x001CBxxx), the angle table the sine and cosine read, the matrix stack, the task manager, an
// emitter with room for a few particles, their pointer array and the particles' offsets, and a row of further emitters
// that chains and a manager task link up.
#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "model/model.h"
#include "task/task.h"

namespace test_support {

class ModelFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kBlock = 0x00265000;       // the matrix stack's block (its first two matrices are scratch)
    static constexpr xmem::GuestAddr kTable = 0x00266000;       // the angle table: 4,096 (sin, cos) pairs, 32 KB
    static constexpr xmem::GuestAddr kTaskManager = 0x00270000; // 0x8840 bytes
    static constexpr xmem::GuestAddr kEmitter = 0x00290000;     // 0x1600 bytes
    static constexpr xmem::GuestAddr kParticleArray = 0x00292000;
    static constexpr xmem::GuestAddr kParticles = 0x00293000;   // particle n at kParticles + n * 0x100
    static constexpr xmem::GuestAddr kOffsets = 0x00296000;     // three floats a particle
    static constexpr xmem::GuestAddr kSpare = 0x00298000;       // 0x7000 bytes for a test's own data
    static constexpr xmem::GuestAddr kChainManager = 0x0029F000;   // a task whose children are emitters
    static constexpr xmem::GuestAddr kEmitters = 0x002A0000;    // emitter n at kEmitters + n * 0x1600, up to 11

    ModelFixture() : GuestMemory(0x001C0000, 0x002B0000) {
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
        // The matrix stack as 0x001BB690 sets it up: the current cell at the third matrix of the block.
        at<uint32_t>(game::matrix::kCurrentCellPointer) = game::matrix::kCurrentCell;
        at<uint32_t>(game::matrix::kCurrentCell) = kBlock + 0x80;
        at<uint32_t>(game::matrix::kScratchMatrix) = kBlock;
        // The task manager as 0x00012210 leaves one: both run lists empty.
        at<uint32_t>(game::task::kManagerPointer) = kTaskManager;
        for (game::task::RunList& list : manager().run_lists) list.last_link = xmem::guest(&list.first);
        emitter().particles = xmem::GuestPtr<xmem::GuestPtr<game::model::Particle>>::at(kParticleArray);
        emitter().offsets = xmem::GuestPtr<float>::at(kOffsets);
    }

    game::model::Emitter& emitter() { return at<game::model::Emitter>(kEmitter); }
    game::task::TaskManager& manager() { return at<game::task::TaskManager>(kTaskManager); }
    game::matrix::Matrix& current_matrix() { return at<game::matrix::Matrix>(at<uint32_t>(game::matrix::kCurrentCell)); }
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

    // --- Chains ---
    game::task::Task& chain_manager() { return at<game::task::Task>(kChainManager); }
    static xmem::GuestAddr chain_emitter_address(uint32_t n) { return kEmitters + n * 0x1600; }
    // Emitter `n` of the row: chain id `chain_id`, next chain id `next`, kind `kind`; a child of the chain manager, after
    // the ones made before it. Its task id is 0x1000 + n.
    game::model::Emitter& add_chain_emitter(uint32_t n, uint32_t chain_id, uint32_t next, int32_t kind = 0) {
        game::model::Emitter& e = at<game::model::Emitter>(chain_emitter_address(n));
        e.task.id = int32_t(0x1000 + n);
        e.chain_id = chain_id;
        e.next_chain_id = next;
        e.kind = kind;
        game::task::Task& parent = chain_manager();
        if (last_child_ == 0) {
            parent.first_child = xmem::GuestPtr<game::task::Task>::at(chain_emitter_address(n));
        } else {
            at<game::task::Task>(last_child_).next = xmem::GuestPtr<game::task::Task>::at(chain_emitter_address(n));
            e.task.previous = xmem::GuestPtr<game::task::Task>::at(last_child_);
        }
        e.task.parent = xmem::GuestPtr<game::task::Task>::at(kChainManager);
        last_child_ = chain_emitter_address(n);
        return e;
    }

  private:
    xmem::GuestAddr last_child_ = 0;
};

inline uint32_t bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace test_support
