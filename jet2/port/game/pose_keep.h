// jet2/port/game: the matrices of a pose, kept for the second time the same pose is asked for.
//
// A stage's people share one model (Progress) a kind. A near one is drawn twice (CEffectList::DrawListDefault: Draw,
// later DrawSecondPass_MAYBE), and others of its kind have posed the shared model in between, so the game poses it
// again: Progress::Animate with the same animation, frame and current matrix (0.1 ms and more of DrawMeshTreeAtKeys in
// a crowd). Animate is a function of exactly these: it walks the model's bone tree from the current matrix, reads the
// animation's keys, and writes the model's `matrices` (the mesh function of a pose, kind 2, draws nothing). So the
// matrices of the first pose are kept under them, and given back when all of them are the same, bit for bit; else the
// model is posed as before. The bone tree and the keys are the model's and the stage's own data, which nothing changes
// while a list is drawn, and nothing is kept longer than that (begin, end).
//
// Memory touched: a near person's matrices (64 bytes a bone) are written here once and read once, about what posing
// writes, instead of the walk over its bones and keys.
#pragma once

#include <stdint.h>
#include <string.h>

struct Jet2PoseKeep {
    static constexpr unsigned kPoses = 64;       // people; more are posed as before
    static constexpr unsigned kMatrices = 768;   // 48 KB

    struct Pose {
        const void * model;
        const void * animation;
        uint32_t frame;
        unsigned first, count;   // in `kept`
        uint32_t at[16];         // the matrix the pose started from
    };

    Pose poses[kPoses];
    alignas(16) float kept[kMatrices][16];
    unsigned poseCount, used;
    bool open;     // poses are given back (from begin to end)
    bool wanted;   // the next pose made is kept
    unsigned given;   // the test asks

    void begin() {
        poseCount = used = 0;
        open = true;
        wanted = false;
    }
    void end() { open = wanted = false; }
    void keep(bool next) { wanted = next; }

    // Writes the kept matrices of this pose into `out`; false: there are none, the caller poses.
    template <class Matrix>
    bool give(Matrix * out, unsigned count, const void * model, const void * animation, float frame, const float * at) {
        static_assert(sizeof(Matrix) == 64, "a matrix of sixteen floats");
        if (!open) return false;
        for (unsigned i = 0; i < poseCount; i++) {
            const Pose & pose = poses[i];
            if (pose.model != model || pose.animation != animation || pose.frame != bitsOf(frame) ||
                pose.count != count || !same(pose.at, at)) {
                continue;
            }
            for (unsigned m = 0; m < count; m++) __builtin_memcpy(&out[m], kept[pose.first + m], 64);
            given++;
            return true;
        }
        return false;
    }

    // Keeps the matrices a pose just made, if the one who asked for it wants them.
    template <class Matrix>
    void take(const Matrix * in, unsigned count, const void * model, const void * animation, float frame,
              const float * at) {
        if (!wanted) return;
        wanted = false;
        if (poseCount == kPoses || count > kMatrices - used) return;
        Pose & pose = poses[poseCount++];
        pose.model = model;
        pose.animation = animation;
        pose.frame = bitsOf(frame);
        pose.first = used;
        pose.count = count;
        __builtin_memcpy(pose.at, at, 64);
        for (unsigned m = 0; m < count; m++) __builtin_memcpy(kept[used + m], &in[m], 64);
        used += count;
    }

private:
    static uint32_t bitsOf(float value) {
        uint32_t bits;
        __builtin_memcpy(&bits, &value, 4);
        return bits;
    }
    static bool same(const uint32_t * kept, const float * matrix) {
        uint32_t words[16];
        __builtin_memcpy(words, matrix, 64);
        uint32_t differs = 0;
        for (int i = 0; i < 16; i++) differs |= words[i] ^ kept[i];
        return differs == 0;
    }
};

inline Jet2PoseKeep jet2_pose_keep;
