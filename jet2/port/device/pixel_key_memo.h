// The pixel shader of a state seen before, found by a digest of the words it is made from (host/device.cpp's Prepare,
// when a word of the pixel key was written). 99th Street changes these words some 630 times a frame between few states,
// and making the 48 words of the key (MakePixelKey) and hashing and comparing its 192 bytes (PixelShader) each time
// costs some 700 cycles a change (CPU capture m31r-street).
//
// The digest covers every word MakePixelKey reads, and the inputs given beside the state (combiners, the stages'
// dimensions, the host's switches), so two states with one digest name the same key.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "pixel_windows.h"
#include "prepare_parts.h"

namespace jet2::device {

// The words the key is made from.
struct PixelKeyWords {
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
};

// Every word the key is made from is one whose writing makes the pixel key again.
constexpr bool pixel_key_words_mark_the_key() {
    for (const PixelKeyWords::Range & range : PixelKeyWords::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++)
            if (!(kWordParts[at] & kPartPixelKey)) return false;
    for (unsigned stage = 0; stage < 4; stage++) {
        const unsigned first = kPreparedRenderWords + stage * kPreparedStageWords + PixelKeyWords::kStage.first;
        for (unsigned at = first; at < first + PixelKeyWords::kStage.count; at++)
            if (!(kWordParts[at] & kPartPixelKey)) return false;
    }
    return true;
}
static_assert(pixel_key_words_mark_the_key());

// The digest is 128 bits of the live words, not a copy of them: the live words are in the cache and the memo's entry
// compared is one line, where comparing with a copy kept with each shader read the 93 words of each of a set's two
// ways, 12 lines of memory mostly not in the cache (1.5 ms a frame on 99th Street, CPU capture m3310-street).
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
// The windows name exactly the words of PixelKeyWords.
constexpr bool windows_match() {
    bool named[146] = {}, wanted[146] = {};
    for (const Window & window : kRenderWindows)
        for (unsigned i = 0; i < 4; i++)
            if (window.used[i]) named[window.first + i] = true;
    for (const PixelKeyWords::Range & range : PixelKeyWords::kRender)
        for (unsigned at = range.first; at < unsigned(range.first) + range.count; at++) wanted[at] = true;
    for (unsigned at = 0; at < 146; at++)
        if (named[at] != wanted[at]) return false;
    bool stage[32] = {};
    for (const Window & window : kStageWindows)
        for (unsigned i = 0; i < 4; i++)
            if (window.used[i]) stage[window.first + i] = true;
    for (unsigned at = 0; at < 32; at++)
        if (stage[at] != (at >= PixelKeyWords::kStage.first &&
                          at < unsigned(PixelKeyWords::kStage.first) + PixelKeyWords::kStage.count))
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

// The digest of a state: the sum over the windows (pixel_windows.h) of each window's share, kept window by window, so
// that a state that differs from the one digested last only in the words of the windows in changed and in the inputs
// costs those windows and not all 28. The shares are added mod 2^64, so a share can be taken out and a new one put in,
// and the answer is the sum over them all. changed must hold every window a word was written in since the last call
// (PreparedParts::take_key_windows).
class PixelKeyDigester {
public:
    PixelDigest of(const uint32_t * render, const uint32_t * stages,
                   const uint32_t (&inputs)[PixelKeyWords::kInputs], uint32_t changed) {
        using namespace pixel_digest;
        uint32_t other = 0;
        for (unsigned i = 0; i < PixelKeyWords::kInputs; i++) {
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
