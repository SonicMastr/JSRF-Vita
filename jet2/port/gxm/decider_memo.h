// What the decider answered for a kept mesh, kept with the mesh (JET2_M55_KEPT_ANSWERS): a mesh drawn again with the same
// programs, textures, samplers, state and the few constants the decisions read gets the same answer, and that is nearly
// every draw of nearly every frame. DecisionKey is everything the decisions read of a draw of kept geometry that can
// differ from one draw of the mesh to the next; decider.cpp make_key fills it.
//
// What is not in the key, because it is fixed for the memo's life:
// - the programs' facts (discard, formula, notest and fallback, vertex alpha source, attribute mask, coordinates): a
//   gpu::Shader is made once and lives as long as the device;
// - a texture's size and whether it is a target: fixed with the texture, which the key names by its facts serial;
// - the mesh's own facts (smallest and largest w, boxes, triangle cells): they change only when its scan is published,
//   which empties the memo (gpu_gxm.cpp GeometryScanned).
// A draw with a border sampler reads the border's alpha and is not kept.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "../device/compare.h"
#include "gpu.h"

namespace gpu {
struct Shader;
}

namespace jet2::gxm {

inline std::atomic<uint32_t> g_facts_serials{0};
// A number never given before (and never 0): of a texture's alpha facts (gpu::Texture::facts_serial) and of a block of
// pixel facts (decider.h).
inline uint32_t next_facts_serial() { return g_facts_serials.fetch_add(1, std::memory_order_relaxed) + 1; }

struct DecisionKey {
    const gpu::Shader* vertex;
    const gpu::Shader* pixel;
    uint32_t texture[4];        // gpu::Texture::facts_serial, which names the texture and its facts; 0: no texture
    uint32_t state[3];          // the fields of gpu::State that the decisions read (state_words)
    // bit 0: a depth target, 1: without blur, 2: pixel constants, 3: vertex alpha facts, 4-5: the vertex alpha's input,
    // 8-11: the options, 16-31: each unit's sampler modes u and v, two bits each (w is read for a border only)
    uint32_t flags;
    uint32_t vertex_alpha;      // the bits of VertexAlphaFacts::alpha
    uint32_t pixel_facts;       // the number of the PixelFacts block; 0: the draw has none
};
static_assert(gpu::ADDRESS_BORDER == 3, "a sampler mode is two bits of the key");
// Compared as words in core registers: no padding up to the last field.
constexpr uint32_t kDecisionKeyWords = offsetof(DecisionKey, pixel_facts) / 4 + 1;
static_assert(kDecisionKeyWords * 4 == 2 * sizeof(void*) + 10 * 4, "no padding in the key");

// The fields of the state that the decisions read, in three words made of whole words of it, so that no byte is stored
// by itself and read back in a word: blendEnable, srcColour, dstColour, srcAlpha; dstAlpha, blendOp, topology,
// depthEnable; depthWrite, stencilWrite, stencilEnable, wireframe.
inline void state_words(const gpu::State& state, uint32_t (&words)[3]) {
    static_assert(offsetof(gpu::State, blendEnable) == 0 && offsetof(gpu::State, srcAlpha) == 3 &&
                      offsetof(gpu::State, dstAlpha) == 4 && offsetof(gpu::State, blendOp) == 5 &&
                      offsetof(gpu::State, depthEnable) == 7 && offsetof(gpu::State, depthWrite) == 8 &&
                      offsetof(gpu::State, stencilEnable) == 10 && offsetof(gpu::State, stencilWrite) == 12 &&
                      offsetof(gpu::State, wireframe) == 17 && offsetof(gpu::State, topology) == 19,
                  "gpu::State has moved");
    uint32_t w[5];
    std::memcpy(w, &state, sizeof w);
    words[0] = w[0];
    words[1] = (w[1] & 0xFF00FFFFu) | (w[4] >> 8 & 0x00FF0000u);
    words[2] = (w[2] & 0x00FF00FFu) | (w[3] & 0xFFu) << 8 | (w[4] & 0xFF00u) << 16;
}

__attribute__((always_inline)) inline bool same_inputs(const DecisionKey& a, const DecisionKey& b) {
    return !jet2::device::words_differ_few<kDecisionKeyWords>(&a, &b);
}

// The whole answer of the decisions: what goes into the draw's record.
struct DecisionAnswer {
    uint8_t alpha;       // AlphaDecision (alpha.h)
    uint8_t blend_off, by_region;
    uint8_t left_out;    // nothing else is written then
    bool operator==(const DecisionAnswer& o) const {
        return alpha == o.alpha && blend_off == o.blend_off && by_region == o.by_region && left_out == o.left_out;
    }
};

// The recording thread's (decider.h), in the gpu::Geometry. An entry is 52 bytes on the Vita. kEntries: a mesh drawn
// twice a frame with two sets of inputs (two action phases) keeps both; the count of JET2_M49_COUNT=1 says how many
// sets the meshes have.
struct DecisionMemo {
    static constexpr uint32_t kEntries = 2;
    struct Entry {
        DecisionKey key;          // key.pixel null: empty
        DecisionAnswer answer;
    };
    Entry entries[kEntries] = {};
    uint8_t next = 0;             // the entry the next new key takes

    __attribute__((always_inline)) const DecisionAnswer* find(const DecisionKey& key) const {
        for (const Entry& entry : entries)
            if (same_inputs(entry.key, key)) return &entry.answer;
        return nullptr;
    }
    // An entry of the same key takes the answer; else the next entry does.
    void keep(const DecisionKey& key, const DecisionAnswer& answer) {
        for (Entry& entry : entries) {
            if (!same_inputs(entry.key, key)) continue;
            entry.answer = answer;
            return;
        }
        entries[next] = Entry{key, answer};
        next = static_cast<uint8_t>((next + 1) % kEntries);
    }
    // The lines of the entries asked for ahead of the draw's record being read.
    void ask() const {
        const char* const at = reinterpret_cast<const char*>(entries);
        for (uint32_t offset = 0; offset < sizeof entries; offset += 32) __builtin_prefetch(at + offset);
    }
};

}  // namespace jet2::gxm
