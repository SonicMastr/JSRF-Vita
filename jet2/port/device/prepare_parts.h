// Prepare (host/device.cpp, patched by device_patches.py) makes again only the parts of a draw whose inputs changed.
// A frame draws some 630 times and writes some 405 of the game's 274 state words, so most draws see
// none of them change, and what Prepare made for the draw before still stands.
//
// The parts, and what decides that one is made again:
//   pixel key        the pixel key and the pixel shader found for it        words, and the inputs given to pixel_key
//   pixel constants  what the pixel shader reads                            words, and the textures' scales and blur
//   fixed state      blend, depth, stencil, fill and cull                   words, and the inputs given to fixed_state
//   sampler 0 to 3   a stage's filters and addressing                       words of its stage, smooth, hd
//   geometry         viewport, scissor, the header's screen fields          no words: targets, viewport, place,
//                                                                           the scene targets (marked)
//   defaults         the header's copy of the current vertex data           marked by its writers
// Everything else Prepare makes is made for every draw.
//
// A state word marks the parts that read it (kWordParts); a word not placed there marks every part. Whatever the
// device thread writes the words with (calls/state_words.cpp) tells words_changed. The other inputs are either
// compared here with what the part was made from, or marked where they are written. The mark is one word of the
// device thread's own: every writer is that thread, or the game thread while the device thread waits.
//
// JET2_PREPARE (or --prepare in jet2.cfg): parts (the default), full (every part made for every draw), check (each
// draw made both ways and the two compared; the full one is drawn).
#pragma once

#include <array>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "compare.h"
#include "pixel_windows.h"

namespace jet2::device {

enum PreparePart : uint32_t {
    kPartPixelKey = 1u << 0,
    kPartPixelConstants = 1u << 1,
    kPartFixedState = 1u << 2,
    kPartSampler0 = 1u << 3,   // then stages 1 to 3
    kPartGeometry = 1u << 7,
    kPartDefaults = 1u << 8,
    kAllParts = (1u << 9) - 1,
};

// The words (calls/state_words.h): D3D__RenderState[146], then D3D__TextureState[4][32].
constexpr uint32_t kPreparedRenderWords = 146, kPreparedStageWords = 32, kPreparedWords = 274;

// The numbers of the states Prepare reads, by Jet2's host/xd3d.h; the patched device.cpp asserts them against it.
namespace word {
constexpr uint32_t kPsAlphaInputs0 = 0, kPsFinalAbcd = 8, kPsFinalEfg = 9, kPsConstant0 = 10, kPsAlphaOutputs0 = 26,
                   kPsRgbInputs0 = 34, kPsFinalConstant0 = 43, kPsFinalConstant1 = 44, kPsRgbOutputs0 = 45,
                   kPsCombinerCount = 53, kPsDotMapping = 55, kPsInputTexture = 56, kZFunc = 57, kAlphaFunc = 58,
                   kAlphaBlendEnable = 59, kAlphaTestEnable = 60, kAlphaRef = 61, kSrcBlend = 62, kDestBlend = 63,
                   kZWriteEnable = 64, kColorWriteEnable = 67, kStencilZFail = 68, kStencilPass = 69,
                   kStencilFunc = 70, kStencilRef = 71, kStencilMask = 72, kStencilWriteMask = 73, kBlendOp = 74,
                   kBlendColor = 75, kFogEnable = 82, kFogTableMode = 83, kFogStart = 84, kFogEnd = 85,
                   kFogDensity = 86, kRangeFogEnable = 87, kLighting = 92, kSpecularEnable = 93, kLocalViewer = 94,
                   kColorVertex = 95, kSpecularMaterialSource = 100, kEmissiveMaterialSource = 103, kAmbient = 105,
                   kPsTextureModes = 117, kFogColor = 119, kFillMode = 120, kNormalizeNormals = 123, kZEnable = 124,
                   kStencilEnable = 125, kStencilFail = 126, kCullMode = 128, kTextureFactor = 129, kZBias = 130;
// of a texture stage
constexpr uint32_t kAddressU = 0, kMipMapLodBias = 6, kMaxAnisotropy = 8, kAlphaKill = 11, kColorOp = 12,
                   kResultArg = 20, kTextureTransformFlags = 21, kBumpEnvMat00 = 22, kBumpEnvLOffset = 27,
                   kTexCoordIndex = 28, kBorderColor = 29;
}  // namespace word

constexpr std::array<uint16_t, kPreparedWords> make_word_parts() {
    std::array<uint16_t, kPreparedWords> parts{};
    for (uint32_t i = 0; i < kPreparedWords; i++) parts[i] = kAllParts;   // not placed: everything is made again
    const auto render = [&parts](uint32_t word, uint32_t which) { parts[word] = static_cast<uint16_t>(which); };

    // the pixel key and its shader (shaders.cpp, MakePixelKey)
    for (uint32_t i = 0; i < 8; i++) {
        render(word::kPsAlphaInputs0 + i, kPartPixelKey);
        render(word::kPsAlphaOutputs0 + i, kPartPixelKey);
        render(word::kPsRgbInputs0 + i, kPartPixelKey);
        render(word::kPsRgbOutputs0 + i, kPartPixelKey);
    }
    for (uint32_t at : {word::kPsFinalAbcd, word::kPsFinalEfg, word::kPsCombinerCount, word::kPsDotMapping,
                        word::kPsInputTexture, word::kAlphaFunc, word::kAlphaTestEnable, word::kFogEnable,
                        word::kFogTableMode, word::kSpecularEnable, word::kPsTextureModes})
        render(at, kPartPixelKey);
    // the pixel constants
    for (uint32_t i = 0; i < 16; i++) render(word::kPsConstant0 + i, kPartPixelConstants);
    for (uint32_t at : {word::kPsFinalConstant0, word::kPsFinalConstant1, word::kFogColor, word::kTextureFactor,
                        word::kAlphaRef, word::kFogStart, word::kFogEnd, word::kFogDensity})
        render(at, kPartPixelConstants);
    // the fixed state
    for (uint32_t at : {word::kZFunc, word::kAlphaBlendEnable, word::kSrcBlend, word::kDestBlend, word::kZWriteEnable,
                        word::kColorWriteEnable, word::kStencilZFail, word::kStencilPass, word::kStencilFunc,
                        word::kStencilRef, word::kStencilMask, word::kStencilWriteMask, word::kBlendOp,
                        word::kBlendColor, word::kFillMode, word::kZEnable, word::kStencilEnable, word::kStencilFail,
                        word::kCullMode})
        render(at, kPartFixedState);
    // read only by what is made for every draw: the fixed pipeline's vertex bits and the reversed depth's bias
    for (uint32_t at : {word::kRangeFogEnable, word::kLighting, word::kLocalViewer, word::kColorVertex,
                        word::kAmbient, word::kNormalizeNormals, word::kZBias})
        render(at, 0);
    for (uint32_t at = word::kSpecularMaterialSource; at <= word::kEmissiveMaterialSource; at++) render(at, 0);

    for (uint32_t stage = 0; stage < 4; stage++) {
        const uint32_t first = kPreparedRenderWords + stage * kPreparedStageWords;
        const uint32_t sampler = kPartSampler0 << stage;
        for (uint32_t state = word::kAddressU; state <= word::kMipMapLodBias; state++) render(first + state, sampler);
        render(first + word::kMaxAnisotropy, sampler);
        render(first + word::kBorderColor, sampler);
        render(first + word::kAlphaKill, kPartPixelKey);
        for (uint32_t state = word::kColorOp; state <= word::kResultArg; state++)
            render(first + state, kPartPixelKey);
        render(first + word::kTextureTransformFlags, kPartPixelKey);
        for (uint32_t state = word::kBumpEnvMat00; state <= word::kBumpEnvLOffset; state++)
            render(first + state, kPartPixelConstants);
        render(first + word::kTexCoordIndex, 0);   // the fixed pipeline's vertex bits
    }
    return parts;
}

inline constexpr std::array<uint16_t, kPreparedWords> kWordParts = make_word_parts();
// and the windows of the pixel key's digest each word lies in (pixel_windows.h)
static_assert(pixel_digest::kStateWordCount == kPreparedWords &&
              pixel_digest::kStateRenderWords == kPreparedRenderWords &&
              pixel_digest::kStateStageWords == kPreparedStageWords);
inline constexpr auto kWordWindows = pixel_digest::make_word_windows();

enum class PrepareMode : uint8_t { kParts, kFull, kCheck };

inline const char * prepare_mode_name(PrepareMode mode) {
    return mode == PrepareMode::kFull ? "full" : mode == PrepareMode::kCheck ? "check" : "parts";
}

// "parts", "full" or "check"; false for anything else (mode is then unchanged).
inline bool parse_prepare_mode(const char * value, PrepareMode & mode) {
    for (PrepareMode candidate : {PrepareMode::kParts, PrepareMode::kFull, PrepareMode::kCheck})
        if (!strcmp(value, prepare_mode_name(candidate))) {
            mode = candidate;
            return true;
        }
    return false;
}

// The census of the "device:" line: the draws prepared, and how often each part was made again.
enum PrepareCensusPart {
    kCensusPixelKey,
    kCensusPixelConstants,
    kCensusSamplers,   // over the four stages
    kCensusFixedState,
    kCensusGeometry,
    kCensusDefaults,
    kCensusParts
};

struct PrepareCensus {
    uint32_t prepared = 0;
    uint32_t made[kCensusParts] = {};

    void add(const PrepareCensus & other) {
        prepared += other.prepared;
        for (int i = 0; i < kCensusParts; i++) made[i] += other.made[i];
    }
};

// A word read by a load into a core register. The change tests that read their inputs where they lie
// (JET2_M56_INPUTS) are made of these: the arrays the other tests build are copied with NEON and compared in core
// registers (CPU capture m3317-street: the two tests below 0.65 ms a frame, the vertex key's copy beside them).
// volatile: else clang takes a float it has loaded already out of its NEON register, lane by lane.
typedef uint32_t __attribute__((may_alias)) AliasedWord;
__attribute__((always_inline)) inline uint32_t core_word(const void * at) {
    return *static_cast<const volatile AliasedWord *>(at);
}

// Whether the vertex constants' key (Prepare's GxmKey: six words of state, then the header by the screen's serial and
// the reversed depth, then a zero) is the one in last. Its twelve words are read where they lie.
__attribute__((always_inline)) inline bool vertex_key_unchanged(const void * last, uint32_t state, uint32_t bytes,
                                                               uint32_t mode, uint32_t fixed0, uint32_t ambient,
                                                               uint32_t programmed, uint32_t serial,
                                                               const void * reverse) {
    const uint8_t * l = static_cast<const uint8_t *>(last), * r = static_cast<const uint8_t *>(reverse);
    const uint32_t differs = (core_word(l) ^ state) | (core_word(l + 4) ^ bytes) | (core_word(l + 8) ^ mode) |
                             (core_word(l + 12) ^ fixed0) | (core_word(l + 16) ^ ambient) |
                             (core_word(l + 20) ^ programmed) | (core_word(l + 24) ^ serial) |
                             (core_word(l + 28) ^ core_word(r)) | (core_word(l + 32) ^ core_word(r + 4)) |
                             (core_word(l + 36) ^ core_word(r + 8)) | (core_word(l + 40) ^ core_word(r + 12)) |
                             core_word(l + 44);
    return differs == 0;
}

// What the parts of the draw before were made from. One thread's. Each function answers "make it again?" and takes
// the answer as done: the part's mark is cleared and the inputs given are kept.
class PreparedParts {
public:
    PrepareMode mode = PrepareMode::kParts;
    PrepareCensus census;
    bool few_words = false;   // compare a part's inputs in core registers (compare.h words_differ_few)

    // Whether what Prepare remembers across draws beside its parts (pixel_key_memo.h) may answer: not while every part
    // is made in full, which the parts are checked against.
    bool full_pass = false;   // check mode's second, full run is under way
    bool memos() const { return mode != PrepareMode::kFull && !full_pass; }

    uint32_t marked() const { return dirty_; }
    void changed(uint32_t parts) { dirty_ |= parts; }
    void everything_changed() { dirty_ = kAllParts; }
    void take_all() { dirty_ = 0; }

    // The state words [first, first + count) were written.
    void words_changed(uint32_t first, uint32_t count) {
        uint32_t parts = 0, windows = 0;
        for (uint32_t i = 0; i < count; i++) {
            parts |= kWordParts[first + i];
            windows |= kWordWindows[first + i];
        }
        dirty_ |= parts;
        key_windows_ |= windows;
    }

    // The windows of the pixel key's digest that hold a word written since this was last asked (PixelKeyDigester).
    // The words alone mark them: everything_changed() makes parts again, the words are as they were.
    uint32_t take_key_windows() {
        const uint32_t windows = key_windows_;
        key_windows_ = 0;
        return windows;
    }

    void prepared_a_draw() { census.prepared++; }

    // inputs: combiners or not, the four stages' dimensions, and the host's switches the key reads.
    bool pixel_key(const uint32_t (&inputs)[6]) { return stale(kPartPixelKey, kCensusPixelKey, inputs, key_); }
    void pixel_key_failed() { dirty_ |= kPartPixelKey; }

    // inputs: the textures' coordinate scales and blur steps. plain: they are the defaults, every scale 1 and every
    // blur 0.
    bool pixel_constants(const uint32_t (&inputs)[16], bool plain = false) {
        scales_plain_ = plain;
        return stale(kPartPixelConstants, kCensusPixelConstants, inputs, scales_);
    }

    // True when pixel_constants would answer no, known without the inputs: a draw of no scaled and no blurred texture
    // (scaled false) after a part made from the defaults and not marked since. Most draws.
    bool pixel_constants_unchanged(bool scaled) const {
        return !scaled && scales_plain_ && !(dirty_ & kPartPixelConstants);
    }

    bool fixed_state(uint32_t inputs) {
        const uint32_t now[1] = {inputs};
        return stale(kPartFixedState, kCensusFixedState, now, state_);
    }

    bool sampler(unsigned stage, uint32_t inputs) {
        const uint32_t now[1] = {inputs};
        uint32_t (&last)[1] = samplers_[stage];
        return stale(kPartSampler0 << stage, kCensusSamplers, now, last);
    }

    // inputs: what the viewport, the scissor and the header's screen fields are made from.
    bool geometry(const uint32_t (&inputs)[12]) {
        if (!stale(kPartGeometry, kCensusGeometry, inputs, geometry_)) return false;
        geometry_serial_++;
        return true;
    }

    // True when geometry() would answer no for these twelve words, read where they lie: no array is built.
    __attribute__((always_inline)) bool geometry_unchanged(uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3,
                                                           uint32_t w4, uint32_t w5, uint32_t w6, uint32_t w7,
                                                           uint32_t w8, uint32_t w9, uint32_t w10,
                                                           uint32_t w11) const {
        if (dirty_ & kPartGeometry) return false;
        const uint32_t * l = geometry_;
        return !((core_word(l) ^ w0) | (core_word(l + 1) ^ w1) | (core_word(l + 2) ^ w2) | (core_word(l + 3) ^ w3) |
                 (core_word(l + 4) ^ w4) | (core_word(l + 5) ^ w5) | (core_word(l + 6) ^ w6) |
                 (core_word(l + 7) ^ w7) | (core_word(l + 8) ^ w8) | (core_word(l + 9) ^ w9) |
                 (core_word(l + 10) ^ w10) | (core_word(l + 11) ^ w11));
    }

    // The header is kept in a buffer for each kind of vertex shader. True when this one is behind the geometry.
    bool copy_screen(bool programmed) {
        uint32_t & held = screen_held_[programmed];
        if (held == geometry_serial_) return false;
        held = geometry_serial_;
        return true;
    }

    bool copy_defaults(bool programmed) {
        if (dirty_ & kPartDefaults) {
            dirty_ &= ~kPartDefaults;
            defaults_serial_++;
        }
        uint32_t & held = defaults_held_[programmed];
        if (held == defaults_serial_) return false;
        held = defaults_serial_;
        census.made[kCensusDefaults]++;
        return true;
    }

    // Check mode: the draws compared, those that differed, and where the draw now made is.
    uint32_t compared = 0, differing = 0;
    uint32_t check_frame = 0, check_draw = 0;

    // Once a second in check mode: what has been compared. False otherwise.
    bool check_line(uint64_t now_us, char * line, size_t size) {
        if (mode != PrepareMode::kCheck || (said_us_ && now_us - said_us_ < 1000000)) return false;
        said_us_ = now_us;
        snprintf(line, size, "device: prepare check since the start: %u compared, %u differing", compared, differing);
        return true;
    }

private:
    template <size_t N>
    bool stale(uint32_t part, PrepareCensusPart counted, const uint32_t (&now)[N], uint32_t (&last)[N]) {
        uint32_t differs = 0;
        if constexpr (N % 4 == 0)
            differs = few_words ? words_differ_few<N>(now, last) : words_differ(now, last, sizeof now);
        else
            for (size_t i = 0; i < N; i++) differs |= now[i] ^ last[i];
        const uint32_t again = (dirty_ & part) | differs;
        dirty_ &= ~part;
        if (!again) return false;
        for (size_t i = 0; i < N; i++) last[i] = now[i];
        census.made[counted]++;
        return true;
    }

    uint64_t said_us_ = 0;
    uint32_t dirty_ = kAllParts;
    uint32_t key_windows_ = pixel_digest::kAllWindows;
    uint32_t geometry_serial_ = 0, defaults_serial_ = 0;
    uint32_t screen_held_[2] = {}, defaults_held_[2] = {};
    uint32_t key_[6] = {};
    uint32_t state_[1] = {};
    uint32_t samplers_[4][1] = {};
    uint32_t geometry_[12] = {};
    uint32_t scales_[16] = {};
    bool scales_plain_ = false;   // scales_ holds the defaults
};

// The device thread's one instance: Prepare and the writers of its inputs.
inline PreparedParts prepared_parts;

// The first byte at which two blocks differ, or -1.
inline int first_differing_byte(const void * a, const void * b, size_t bytes) {
    const uint8_t * x = static_cast<const uint8_t *>(a), * y = static_cast<const uint8_t *>(b);
    for (size_t i = 0; i < bytes; i++)
        if (x[i] != y[i]) return static_cast<int>(i);
    return -1;
}

// Check mode: the first field of two prepared draws that differs, or null. Every field Prepare writes; the constants
// behind the two pointers are compared by the caller. Record is host/device.cpp's DrawRecord.
template <class Record>
const char * prepared_difference(const Record & a, const Record & b) {
    const auto differ = [](const auto & x, const auto & y) { return memcmp(&x, &y, sizeof x) != 0; };
    if (differ(a.copyTo, b.copyTo)) return "copyTo";
    if (differ(a.copyFrom, b.copyFrom)) return "copyFrom";
    const auto & x = a.draw;
    const auto & y = b.draw;
    if (differ(x.colour, y.colour)) return "colour";
    if (differ(x.depth, y.depth)) return "depth";
    if (differ(x.textures, y.textures)) return "textures";
    if (differ(x.samplers, y.samplers)) return "samplers";
    if (differ(x.viewport, y.viewport)) return "viewport";
    if (differ(x.scissor, y.scissor)) return "scissor";
    if (differ(x.vertexShader, y.vertexShader)) return "vertexShader";
    if (differ(x.pixelShader, y.pixelShader)) return "pixelShader";
    if (differ(x.state, y.state)) return "state";
    if (differ(x.blendFactor, y.blendFactor)) return "blendFactor";
    if (differ(x.stencilRef, y.stencilRef)) return "stencilRef";
    if (differ(x.vertexConstants, y.vertexConstants)) return "vertexConstants";
    if (differ(x.vertexConstantBytes, y.vertexConstantBytes)) return "vertexConstantBytes";
    if (differ(x.pixelConstants, y.pixelConstants)) return "pixelConstants";
    if (differ(x.pixelConstantBytes, y.pixelConstantBytes)) return "pixelConstantBytes";
    if (differ(x.vertexConstantsGeneration, y.vertexConstantsGeneration)) return "vertexConstantsGeneration";
    if (differ(x.pixelConstantsGeneration, y.pixelConstantsGeneration)) return "pixelConstantsGeneration";
    return nullptr;
}

}  // namespace jet2::device
