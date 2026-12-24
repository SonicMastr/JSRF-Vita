// The pixel shader of a state seen before, found by comparing the words it is made from (host/device.cpp's Prepare,
// when a word of the pixel key was written). 99th Street changes these words 628 times a frame between few states,
// and each time Jet2 made the 48 words of the key (MakePixelKey) and hashed and compared its 192 bytes (PixelShader):
// some 700 cycles a change (CPU capture m31r-street). Here the live words are compared with a copy kept with the
// shader, at the cost of one compare.
//
// The copy holds every word MakePixelKey reads, and the inputs given beside the state (combiners, the stages'
// dimensions, the host's switches), so a hit names the same key. The set a state is looked for in is chosen by a few
// of its words: that only places it, the compare decides.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include "prepare_parts.h"

namespace jet2::device {

class PixelKeyMemo {
public:
    struct Range {
        uint16_t first, count;
    };
    // Of D3D__RenderState: what MakePixelKey reads (shaders.cpp).
    static constexpr Range kRender[] = {
        { uint16_t(word::kPsAlphaInputs0), 10 },    // and the final combiner's ABCD and EFG
        { uint16_t(word::kPsAlphaOutputs0), 16 },   // and the colour inputs
        { uint16_t(word::kPsRgbOutputs0), 9 },      // and the combiner count
        { uint16_t(word::kPsDotMapping), 2 },       // and the input textures
        { uint16_t(word::kAlphaFunc), 1 },          { uint16_t(word::kAlphaTestEnable), 1 },
        { uint16_t(word::kFogEnable), 2 },          { uint16_t(word::kSpecularEnable), 1 },
        { uint16_t(word::kPsTextureModes), 1 },
    };
    // Of each stage of D3D__TextureState: alpha kill, the colour and alpha operations and their arguments, the result
    // and the transform flags.
    static constexpr Range kStage = { uint16_t(word::kAlphaKill), 11 };

    static constexpr unsigned kInputs = 6;
    static constexpr unsigned kWords = kInputs + 43 + 4 * 11;

    // The shader of the state the words are now, or null.
    const void * find(const uint32_t * render, const uint32_t * stages, const uint32_t (&inputs)[kInputs]) const {
        const Set & set = sets_[set_of(render, stages, inputs)];
        for (const Entry & entry : set.way)
            if (entry.shader && same(entry.words, render, stages, inputs)) return entry.shader;
        return nullptr;
    }

    // Keeps shader for the state the words are now, in place of the older of its set's two.
    void put(const uint32_t * render, const uint32_t * stages, const uint32_t (&inputs)[kInputs],
             const void * shader) {
        Set & set = sets_[set_of(render, stages, inputs)];
        Entry & entry = set.way[set.next ^= 1];
        uint32_t * to = entry.words;
        memcpy(to, inputs, sizeof inputs);
        to += kInputs;
        for (const Range & range : kRender) {
            memcpy(to, render + range.first, range.count * 4);
            to += range.count;
        }
        for (unsigned stage = 0; stage < 4; stage++, to += kStage.count)
            memcpy(to, stages + stage * kPreparedStageWords + kStage.first, kStage.count * 4);
        entry.shader = shader;
    }

private:
    static constexpr unsigned kSets = 32;

    struct alignas(32) Entry {
        uint32_t words[kWords] = {};
        const void * shader = nullptr;
    };
    struct Set {
        Entry way[2];
        unsigned next = 0;
    };

    static unsigned set_of(const uint32_t * render, const uint32_t * stages, const uint32_t (&inputs)[kInputs]) {
        uint32_t h = render[word::kPsRgbInputs0] * 2654435761u;
        h ^= (render[word::kPsAlphaInputs0] + (render[word::kPsCombinerCount] << 7)) * 2246822519u;
        h ^= (render[word::kPsFinalAbcd] + stages[word::kColorOp] + (inputs[1] << 8 ^ inputs[2] << 16 ^ inputs[0])) *
             3266489917u;
        return h >> (32 - 5);
    }

    // Four words at a time in one register, and one look at it at the end (compare.h says why intrinsics).
    class Differences {
    public:
        void add(const uint32_t * a, const uint32_t * b, unsigned count) {
#if defined(__ARM_NEON)
            for (; count >= 4; count -= 4, a += 4, b += 4)
                four_ = vorrq_u32(four_, veorq_u32(vld1q_u32(a), vld1q_u32(b)));
#endif
            for (unsigned i = 0; i < count; i++) rest_ |= a[i] ^ b[i];
        }
        bool any() const {
#if defined(__ARM_NEON)
            const uint32x2_t halves = vorr_u32(vget_low_u32(four_), vget_high_u32(four_));
            return (rest_ | vget_lane_u32(vpmax_u32(halves, halves), 0)) != 0;
#else
            return rest_ != 0;
#endif
        }

    private:
#if defined(__ARM_NEON)
        uint32x4_t four_ = vdupq_n_u32(0);
#endif
        uint32_t rest_ = 0;
    };

    static bool same(const uint32_t * kept, const uint32_t * render, const uint32_t * stages,
                     const uint32_t (&inputs)[kInputs]) {
        Differences differences;
        differences.add(kept, inputs, kInputs);
        kept += kInputs;
        for (const Range & range : kRender) {
            differences.add(kept, render + range.first, range.count);
            kept += range.count;
        }
        for (unsigned stage = 0; stage < 4; stage++, kept += kStage.count)
            differences.add(kept, stages + stage * kPreparedStageWords + kStage.first, kStage.count);
        return !differences.any();
    }

    Set sets_[kSets];
};

// Every word the copy holds is one whose writing makes the pixel key again, and they are kWords with the inputs.
constexpr bool pixel_memo_words_mark_the_key() {
    unsigned words = PixelKeyMemo::kInputs;
    for (const PixelKeyMemo::Range & range : PixelKeyMemo::kRender) {
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++)
            if (!(kWordParts[at] & kPartPixelKey)) return false;
        words += range.count;
    }
    for (unsigned stage = 0; stage < 4; stage++) {
        const unsigned first = kPreparedRenderWords + stage * kPreparedStageWords + PixelKeyMemo::kStage.first;
        for (unsigned at = first; at < first + PixelKeyMemo::kStage.count; at++)
            if (!(kWordParts[at] & kPartPixelKey)) return false;
        words += PixelKeyMemo::kStage.count;
    }
    return words == PixelKeyMemo::kWords;
}
static_assert(pixel_memo_words_mark_the_key());

}  // namespace jet2::device
