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

#include "pixel_windows.h"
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

// The same by a 128-bit digest of the live words instead of a copy of them (JET2_M33_PIXELDIGEST). Comparing with the
// copy read the 93 words kept with the shader, 12 lines of memory mostly not in the cache, for each of a set's two
// ways: 1.5 ms a frame on 99th Street for some 630 changes (CPU capture m3310-street). The live words are in the cache,
// and the entry compared is one line.
//
// The digest is NH (the hash of UMAC): the words, each with a fixed random key added, multiplied in pairs to 64 bits
// and summed in two lanes. For any two different states the chance that keys chosen at random give the same sum is
// 2^-32, whatever the words are (a multiply-and-xor chain is not so: a difference in the top bit survives it and a
// second one cancels it, which the patched Prepare test found). The pairs cost one multiply for two words and no step
// waits for the one before. JET2_PREPARE=check compares every draw made with the memo against one made without it.
struct PixelDigest {
    uint64_t lane[2];
    bool operator==(const PixelDigest & o) const { return ((lane[0] ^ o.lane[0]) | (lane[1] ^ o.lane[1])) == 0; }
};

namespace pixel_digest {
// The windows name exactly the words of PixelKeyMemo's ranges.
constexpr bool windows_match() {
    bool named[146] = {}, wanted[146] = {};
    for (const Window & window : kRenderWindows)
        for (unsigned i = 0; i < 4; i++)
            if (window.used[i]) named[window.first + i] = true;
    for (const PixelKeyMemo::Range & range : PixelKeyMemo::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++) wanted[at] = true;
    for (unsigned at = 0; at < 146; at++)
        if (named[at] != wanted[at]) return false;
    bool stage[32] = {};
    for (const Window & window : kStageWindows)
        for (unsigned i = 0; i < 4; i++)
            if (window.used[i]) stage[window.first + i] = true;
    for (unsigned at = 0; at < 32; at++)
        if (stage[at] != (at >= PixelKeyMemo::kStage.first &&
                          at < unsigned(PixelKeyMemo::kStage.first) + PixelKeyMemo::kStage.count))
            return false;
    return true;
}
static_assert(windows_match());

typedef uint32_t Lanes __attribute__((vector_size(16)));   // NEON on the Vita
typedef uint32_t Half __attribute__((vector_size(8)));
typedef uint64_t Sums __attribute__((vector_size(16)));

__attribute__((always_inline)) inline Lanes load(const uint32_t * from) {
    Lanes lanes;
    memcpy(&lanes, from, sizeof lanes);
    return lanes;
}

// The keys: splitmix64 from a fixed seed, so that every run and every build has the same.
struct Keys {
    uint32_t of[kWindows][4];
};
constexpr Keys make_keys() {
    Keys keys{};
    uint64_t seed = 0x2545F4914F6CDD1Dull;
    for (auto & window : keys.of)
        for (uint32_t & key : window) {
            seed += 0x9E3779B97F4A7C15ull;
            uint64_t z = seed;
            z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ z >> 27) * 0x94D049BB133111EBull;
            key = static_cast<uint32_t>(z ^ z >> 31);
        }
    return keys;
}
inline constexpr Keys kKeys = make_keys();

// One window's share of the sum: its words, masked, each with its key added, multiplied in pairs to 64 bits.
__attribute__((always_inline)) inline Sums product_of(Lanes value, unsigned window) {
    value += load(kKeys.of[window]);
    Half low, high;
    memcpy(&low, &value, sizeof low);
    memcpy(&high, reinterpret_cast<const char *>(&value) + sizeof low, sizeof high);
    return __builtin_convertvector(low, Sums) * __builtin_convertvector(high, Sums);
}

// Where a window's words are: in the key's inputs (0), the render words (1) or the stage words (2), at this word.
struct WindowPlace {
    uint32_t used[4];
    uint16_t at;
    uint8_t source;
};
struct WindowPlaces {
    WindowPlace of[kWindows];
};
constexpr WindowPlaces make_places() {
    WindowPlaces places{};
    for (unsigned w = 0; w < kFirstRender; w++) places.of[w] = { { kAll, kAll, kAll, kAll }, uint16_t(w * 4), 0 };
    for (unsigned w = 0; w < kRenderCount; w++) {
        const Window & window = kRenderWindows[w];
        places.of[kFirstRender + w] = { { window.used[0], window.used[1], window.used[2], window.used[3] },
                                        window.first, 1 };
    }
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned w = 0; w < kStageCount; w++) {
            const Window & window = kStageWindows[w];
            places.of[kFirstStage + stage * kStageCount + w] = {
                { window.used[0], window.used[1], window.used[2], window.used[3] },
                uint16_t(stage * kStateStageWords + window.first), 2 };
        }
    return places;
}
inline constexpr WindowPlaces kPlaces = make_places();
}  // namespace pixel_digest

inline PixelDigest pixel_key_digest(const uint32_t * render, const uint32_t * stages,
                                    const uint32_t (&inputs)[PixelKeyMemo::kInputs]) {
    using namespace pixel_digest;
    static_assert(PixelKeyMemo::kInputs == 6, "two windows of inputs");
    const uint32_t tail[4] = { inputs[4], inputs[5], 0, 0 };
    Sums sums = { 0, 0 };
    unsigned at = 0;
    const auto add = [&](Lanes value) { sums += product_of(value, at++); };
    add(load(inputs));
    add(load(tail));
    for (const Window & window : kRenderWindows) add(load(render + window.first) & load(window.used));
    for (unsigned stage = 0; stage < 4; stage++)
        for (const Window & window : kStageWindows)
            add(load(stages + stage * kPreparedStageWords + window.first) & load(window.used));
    PixelDigest digest;
    memcpy(digest.lane, &sums, sizeof digest.lane);
    return digest;
}

// pixel_key_digest, where the state differs from the one digested last only in the words of the windows in changed
// and in the inputs: each window's share of the sum is kept, so a write of a word or two costs one or two windows and
// not the 28 (JET2_M47_DIGEST). The shares are added mod 2^64, so a share can be taken out and a new one put in, and
// the answer is pixel_key_digest's own. changed must hold every window a word was written in since the last call
// (PreparedParts::take_key_windows).
class PixelKeyDigester {
public:
    PixelDigest of(const uint32_t * render, const uint32_t * stages,
                   const uint32_t (&inputs)[PixelKeyMemo::kInputs], uint32_t changed) {
        using namespace pixel_digest;
        uint32_t other = 0;
        for (unsigned i = 0; i < PixelKeyMemo::kInputs; i++) {
            other |= inputs[i] ^ inputs_[i];
            inputs_[i] = inputs[i];
        }
        // Under --no-fog DrawPlaced writes D3D__RenderState[RS_FOGENABLE] as 0 around Prepare and puts it back, telling
        // no one: that bit is one of the inputs, so their change is the time to read the word again
        if (other) changed |= ((1u << kFirstRender) - 1) | kWordWindows[word::kFogEnable];
        if (!primed_) changed = kAllWindows;
        primed_ = true;
        const uint32_t * const sources[3] = { inputs_, render, stages };
        for (; changed; changed &= changed - 1) {
            const unsigned window = __builtin_ctz(changed);
            const WindowPlace & place = kPlaces.of[window];
            const Sums share = product_of(load(sources[place.source] + place.at) & load(place.used), window);
            sums_ += share - shares_[window];
            shares_[window] = share;
        }
        PixelDigest digest;
        memcpy(digest.lane, &sums_, sizeof digest.lane);
        return digest;
    }

private:
    pixel_digest::Sums shares_[pixel_digest::kWindows] = {};
    pixel_digest::Sums sums_ = {};
    uint32_t inputs_[8] = {};   // the two input windows: the six inputs and two zeros
    bool primed_ = false;
};

class PixelDigestMemo {
public:
    const void * find(const PixelDigest & digest) const {
        const Set & set = sets_[set_of(digest)];
        for (const Entry & entry : set.way)
            if (entry.shader && entry.digest == digest) return entry.shader;
        return nullptr;
    }
    void put(const PixelDigest & digest, const void * shader) {
        Set & set = sets_[set_of(digest)];
        Entry & entry = set.way[set.next ^= 1];
        entry.digest = digest;
        entry.shader = shader;
    }

private:
    static unsigned set_of(const PixelDigest & digest) {
        return (uint32_t(digest.lane[0] >> 32) ^ uint32_t(digest.lane[1])) & 31;
    }

    struct alignas(32) Entry {
        PixelDigest digest = {};
        const void * shader = nullptr;
    };
    struct Set {
        Entry way[2];
        unsigned next = 0;
    };
    Set sets_[32];
};

}  // namespace jet2::device
