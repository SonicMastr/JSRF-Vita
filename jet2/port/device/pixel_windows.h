// The words the pixel key is made from, as windows of four consecutive words: pixel_key_memo.h digests them, and
// prepare_parts.h says which windows a written word lies in.
#pragma once

#include <stdint.h>

#include <array>

namespace jet2::device::pixel_digest {

// Four consecutive words at first, of which those with all bits set in used are the key's: the rest are masked out.
struct Window {
    uint16_t first;
    uint32_t used[4];
};
constexpr uint32_t kAll = ~0u;
// Of D3D__RenderState.
inline constexpr Window kRenderWindows[] = {
    { 0, { kAll, kAll, kAll, kAll } },   { 4, { kAll, kAll, kAll, kAll } },   { 8, { kAll, kAll, 0, 0 } },
    { 26, { kAll, kAll, kAll, kAll } },  { 30, { kAll, kAll, kAll, kAll } },  { 34, { kAll, kAll, kAll, kAll } },
    { 38, { kAll, kAll, kAll, kAll } },  { 45, { kAll, kAll, kAll, kAll } },  { 49, { kAll, kAll, kAll, kAll } },
    { 53, { kAll, 0, kAll, kAll } },     { 58, { kAll, 0, kAll, 0 } },        { 82, { kAll, kAll, 0, 0 } },
    { 93, { kAll, 0, 0, 0 } },           { 117, { kAll, 0, 0, 0 } },
};
// Of each stage's words.
inline constexpr Window kStageWindows[] = {
    { 11, { kAll, kAll, kAll, kAll } }, { 15, { kAll, kAll, kAll, kAll } }, { 19, { kAll, kAll, kAll, 0 } },
};

// The windows in the order of the digest's keys: two of the key's inputs, the render windows, then each stage's.
constexpr unsigned kRenderCount = sizeof kRenderWindows / sizeof *kRenderWindows;
constexpr unsigned kStageCount = sizeof kStageWindows / sizeof *kStageWindows;
constexpr unsigned kFirstRender = 2;
constexpr unsigned kFirstStage = kFirstRender + kRenderCount;
constexpr unsigned kWindows = kFirstStage + 4 * kStageCount;
static_assert(kWindows < 32, "a set of them is a word");
constexpr uint32_t kAllWindows = (1u << kWindows) - 1;

// The state words (calls/state_words.h): D3D__RenderState[146], then D3D__TextureState[4][32].
constexpr uint32_t kStateRenderWords = 146, kStateStageWords = 32, kStateWordCount = 274;

// For each state word, the windows it lies in, a bit each.
constexpr std::array<uint32_t, kStateWordCount> make_word_windows() {
    std::array<uint32_t, kStateWordCount> windows{};
    for (unsigned w = 0; w < kRenderCount; w++)
        for (unsigned i = 0; i < 4; i++)
            if (kRenderWindows[w].used[i]) windows[kRenderWindows[w].first + i] |= 1u << (kFirstRender + w);
    for (unsigned stage = 0; stage < 4; stage++)
        for (unsigned w = 0; w < kStageCount; w++)
            for (unsigned i = 0; i < 4; i++)
                if (kStageWindows[w].used[i])
                    windows[kStateRenderWords + stage * kStateStageWords + kStageWindows[w].first + i] |=
                        1u << (kFirstStage + stage * kStageCount + w);
    return windows;
}

}  // namespace jet2::device::pixel_digest
