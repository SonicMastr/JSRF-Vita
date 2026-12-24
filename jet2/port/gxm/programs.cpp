#include "programs.h"

#include <cstring>

namespace jet2::gxm {
namespace {

static_assert(static_cast<int>(ShaderStage::kVertex) == gpu::STAGE_VERTEX &&
                  static_cast<int>(ShaderStage::kPixel) == gpu::STAGE_PIXEL,
              "the bank numbers stages as gpu.h does");

// textureScale of the pixel constants, a float4 a stage (tools/jet2shaders/translate.py lays the block out).
constexpr size_t kTextureScaleOffset = 336;
constexpr unsigned kTextureStages = 4;

BlendFactor blend_factor(uint8_t value, bool alpha_channel, bool* approximated) {
    switch (value) {
        case gpu::BLEND_ZERO: return BlendFactor::kZero;
        case gpu::BLEND_ONE: return BlendFactor::kOne;
        case gpu::BLEND_SRC_COLOR: return BlendFactor::kSrcColor;
        case gpu::BLEND_INV_SRC_COLOR: return BlendFactor::kOneMinusSrcColor;
        case gpu::BLEND_SRC_ALPHA: return BlendFactor::kSrcAlpha;
        case gpu::BLEND_INV_SRC_ALPHA: return BlendFactor::kOneMinusSrcAlpha;
        case gpu::BLEND_DEST_ALPHA: return BlendFactor::kDstAlpha;
        case gpu::BLEND_INV_DEST_ALPHA: return BlendFactor::kOneMinusDstAlpha;
        case gpu::BLEND_DEST_COLOR: return BlendFactor::kDstColor;
        case gpu::BLEND_INV_DEST_COLOR: return BlendFactor::kOneMinusDstColor;
        // Direct3D's saturate factor is (f, f, f, 1): one in the alpha channel.
        case gpu::BLEND_SRC_ALPHA_SAT: return alpha_channel ? BlendFactor::kOne : BlendFactor::kSrcAlphaSaturate;
        // libgxm has no constant blend factor (SceGxmBlendFactor).
        case gpu::BLEND_FACTOR: *approximated = true; return BlendFactor::kSrcAlpha;
        case gpu::BLEND_INV_FACTOR: *approximated = true; return BlendFactor::kOneMinusSrcAlpha;
        default: return BlendFactor::kOne;
    }
}

BlendFunc blend_func(uint8_t op) {
    switch (op) {
        case gpu::OP_SUBTRACT: return BlendFunc::kSubtract;
        case gpu::OP_REV_SUBTRACT: return BlendFunc::kReverseSubtract;
        case gpu::OP_MIN: return BlendFunc::kMin;
        case gpu::OP_MAX: return BlendFunc::kMax;
        default: return BlendFunc::kAdd;
    }
}

// The patch in 31 bits, for the cache's keys.
uint64_t patch_bits(const FragmentPatch& patch) {
    uint64_t bits = static_cast<uint64_t>(patch.format);
    bits = bits << 1 | patch.blended;
    bits = bits << 4 | patch.color_mask;
    bits = bits << 3 | static_cast<uint64_t>(patch.color_func);
    bits = bits << 3 | static_cast<uint64_t>(patch.alpha_func);
    bits = bits << 4 | static_cast<uint64_t>(patch.color_src);
    bits = bits << 4 | static_cast<uint64_t>(patch.color_dst);
    bits = bits << 4 | static_cast<uint64_t>(patch.alpha_src);
    bits = bits << 4 | static_cast<uint64_t>(patch.alpha_dst);
    return bits;
}

// How the draw's vertices lie, in 16 bits of a key: the id of a packed layout, and for float4s the stride (ids of packed
// layouts number past the largest stride, vertex_layout.h).
uint64_t vertex_form(const DrawSetup& setup) {
    return setup.layout != nullptr ? setup.layout->id : setup.stride;
}

}  // namespace

ShaderRef resolve_shader(const Bank& bank, LookupLog& log, gpu::Stage stage, std::string_view source,
                         uint16_t attributes) {
    ShaderRef ref;
    ref.hash = fnv1a64(source);
    ref.stage = static_cast<ShaderStage>(stage);
    const bool vertex = ref.stage == ShaderStage::kVertex;
    // A pixel source declares no attributes, whatever the caller passes.
    ref.mask = vertex ? attributes : 0;
    ref.full = bank.find(ref.hash, ref.stage, ShaderVariant::kFull, ref.mask);
    if (ref.full >= 0) {
        log.hit();
        if (!vertex) {
            ref.noblur = bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlur, ref.mask);
            ref.notest = bank.find(ref.hash, ref.stage, ShaderVariant::kNoTest, ref.mask);
            ref.noblur_notest = bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoTest, ref.mask);
            ref.noblur_noscale = bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoScale, ref.mask);
            ref.noblur_notest_noscale =
                bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoTestNoScale, ref.mask);
        }
        return ref;
    }

    log.miss(ref.stage, ref.mask, ref.hash, source);
    ref.fallback = true;
    uint64_t number = kFallbackPixel;
    if (vertex) {
        number = 0;
        if (ref.mask & kFallbackColourMask) number |= kFallbackHasColour;
        if (ref.mask & kFallbackTexcoordMask) number |= kFallbackHasTexcoord;
        // Only the fixed-function sources that transform have this member; the others take screen coordinates.
        if (source.find("worldViewProjection") != std::string_view::npos) number |= kFallbackUntransformed;
    }
    // Bank::open made sure every fallback is there.
    ref.full = bank.find(number, ref.stage, ShaderVariant::kFallback, vertex ? fallback_vertex_mask(number) : 0);
    return ref;
}

bool colour_unused(const gpu::State& state) {
    if ((state.writeMask & 15) == 0) return true;
    return state.blendEnable != 0 && state.blendOp == gpu::OP_ADD && state.srcColour == gpu::BLEND_ZERO &&
           state.dstColour == gpu::BLEND_ONE && state.srcAlpha == gpu::BLEND_ZERO && state.dstAlpha == gpu::BLEND_ONE;
}

ShaderRef resolve_reference(const Bank& bank, const Bank& reference, const ShaderRef& main, bool* covered) {
    ShaderRef found = main;
    *covered = true;
    if (main.fallback) return found;
    const auto entry = [&](int32_t mine, ShaderVariant variant) -> int32_t {
        if (mine < 0) return -1;
        const int32_t other = reference.find(main.hash, main.stage, variant, main.mask);
        if (other < 0) {
            *covered = false;
            return mine;
        }
        const BankProgram own = bank.at(static_cast<uint32_t>(mine));
        const BankProgram theirs = reference.at(static_cast<uint32_t>(other));
        if (own.gxp_size == theirs.gxp_size && std::memcmp(own.gxp, theirs.gxp, own.gxp_size) == 0) return mine;
        return static_cast<int32_t>(bank.size()) + other;
    };
    found.full = entry(main.full, ShaderVariant::kFull);
    found.noblur = entry(main.noblur, ShaderVariant::kNoBlur);
    found.notest = entry(main.notest, ShaderVariant::kNoTest);
    found.noblur_notest = entry(main.noblur_notest, ShaderVariant::kNoBlurNoTest);
    // A reference build has no program without the scale, and its draws then take the one without blur.
    const auto if_held = [&](int32_t mine, ShaderVariant variant) -> int32_t {
        return reference.find(main.hash, main.stage, variant, main.mask) < 0 ? -1 : entry(mine, variant);
    };
    found.noblur_noscale = if_held(main.noblur_noscale, ShaderVariant::kNoBlurNoScale);
    found.noblur_notest_noscale = if_held(main.noblur_notest_noscale, ShaderVariant::kNoBlurNoTestNoScale);
    return found;
}

bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
    if (pixel.noblur < 0 || pixel_constants == nullptr || bytes < kTextureScaleOffset + kTextureStages * 16)
        return false;
    const uint8_t sampled = bank.at(static_cast<uint32_t>(pixel.full)).samplers;
    const uint8_t* constants = static_cast<const uint8_t*>(pixel_constants);
    for (unsigned stage = 0; stage < kTextureStages; ++stage) {
        if (!(sampled >> stage & 1)) continue;
        float step;   // textureScale[stage].z
        std::memcpy(&step, constants + kTextureScaleOffset + 16 * stage + 8, sizeof step);
        if (step != 0.0f) return false;
    }
    return true;
}

bool scale_is_one(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
    if (pixel.noblur_noscale < 0 || pixel_constants == nullptr ||
        bytes < kTextureScaleOffset + kTextureStages * 16)
        return false;
    const BankProgram program = bank.at(static_cast<uint32_t>(pixel.full));
    const unsigned sampled = program.samplers & ~program.cubes;
    const uint8_t* constants = static_cast<const uint8_t*>(pixel_constants);
    for (unsigned stage = 0; stage < kTextureStages; ++stage) {
        if (!(sampled >> stage & 1)) continue;
        float scale[2];   // textureScale[stage].xy
        std::memcpy(scale, constants + kTextureScaleOffset + 16 * stage, sizeof scale);
        if (scale[0] != 1.0f || scale[1] != 1.0f) return false;
    }
    return true;
}

FragmentPatch fragment_patch(const gpu::State& state, gpu::Format target, bool* approximated) {
    *approximated = false;
    FragmentPatch patch;
    patch.format = target == gpu::FORMAT_FLOAT16 ? OutputFormat::kHalf4 : OutputFormat::kUchar4;
    // writeMask is 1 r, 2 g, 4 b, 8 a; SceGxmColorMask is 1 a, 2 r, 4 g, 8 b.
    const uint8_t mask = static_cast<uint8_t>((state.writeMask & 7) << 1 | (state.writeMask >> 3 & 1));
    if (mask == 0) {
        // A zero mask would disable the program and with it its discard and depth: write every channel, unchanged.
        patch.blended = true;
        patch.color_mask = 15;
        patch.color_func = patch.alpha_func = BlendFunc::kAdd;
        patch.color_src = patch.alpha_src = BlendFactor::kZero;
        patch.color_dst = patch.alpha_dst = BlendFactor::kOne;
        return patch;
    }

    if (state.blendEnable) {
        const BlendFunc func = blend_func(state.blendOp);
        if (func == BlendFunc::kMin || func == BlendFunc::kMax) {
            // Direct3D ignores the factors; libgxm requires ONE.
            patch.color_dst = patch.alpha_dst = BlendFactor::kOne;
        } else {
            patch.color_src = blend_factor(state.srcColour, false, approximated);
            patch.color_dst = blend_factor(state.dstColour, false, approximated);
            patch.alpha_src = blend_factor(state.srcAlpha, true, approximated);
            patch.alpha_dst = blend_factor(state.dstAlpha, true, approximated);
        }
        const bool copies = func == BlendFunc::kAdd && patch.color_src == BlendFactor::kOne &&
                            patch.color_dst == BlendFactor::kZero && patch.alpha_src == BlendFactor::kOne &&
                            patch.alpha_dst == BlendFactor::kZero;
        if (!copies) patch.color_func = patch.alpha_func = func;
    }
    patch.blended = patch.color_func != BlendFunc::kNone || mask != 15;
    if (patch.blended) patch.color_mask = mask;
    return patch;
}

ProgramCache::ProgramCache(const Bank& bank, PatcherBackend& backend, const Bank* reference, LookupLog* log)
    : bank_(bank),
      reference_(reference),
      backend_(backend),
      log_(log),
      ids_(bank.size() + (reference != nullptr ? reference->size() : 0)),
      registrations_(ids_.size(), Registration::kNone) {}

BankProgram ProgramCache::program_at(int32_t entry) const {
    const uint32_t number = static_cast<uint32_t>(entry);
    return number < bank_.size() ? bank_.at(number) : reference_->at(number - bank_.size());
}

ProgramCache::~ProgramCache() {
    vertex_programs_.for_each([this](void* program) { backend_.release_vertex_program(program); });
    fragment_programs_.for_each([this](void* program) { backend_.release_fragment_program(program); });
    for (size_t entry = 0; entry < ids_.size(); ++entry)
        if (registrations_[entry] == Registration::kDone) backend_.unregister_program(ids_[entry]);
}

bool ProgramCache::registered(int32_t entry, uintptr_t* id) {
    Registration& registration = registrations_[static_cast<size_t>(entry)];
    if (registration == Registration::kNone) {
        const BankProgram program = program_at(entry);
        const bool done = backend_.register_program(program.gxp, program.gxp_size, &ids_[static_cast<size_t>(entry)]);
        registration = done ? Registration::kDone : Registration::kFailed;
        if (done) ++stats_.registered;
    }
    *id = ids_[static_cast<size_t>(entry)];
    return registration == Registration::kDone;
}

void* ProgramCache::vertex_program(int32_t entry, uint16_t mask, const DrawSetup& setup) {
    const Key key{static_cast<uint64_t>(entry) | static_cast<uint64_t>(mask) << 32 | vertex_form(setup) << 48,
                  setup.index32};
    if (void* const* found = vertex_programs_.find(key.a, key.b)) return *found;
    uintptr_t id;
    if (vertex_programs_.full() || !registered(entry, &id)) return nullptr;

    const BankProgram program = program_at(entry);
    VertexPatch patch;
    patch.stride = setup.layout != nullptr ? setup.layout->stride : setup.stride;
    patch.index32 = setup.index32;
    patch.count = program.attribute_count;
    for (unsigned i = 0; i < program.attribute_count; ++i) {
        // The offset follows the draw's vertices: a fallback reads the vertex of the program it stands in for.
        const BankAttribute attribute = program.attribute(i);
        VertexSlot& slot = patch.slots[i];
        slot.reg = attribute.reg;
        if (setup.layout == nullptr) {
            slot.offset = static_cast<uint16_t>(attribute_offset(mask, attribute.attribute));
            continue;
        }
        const jet2gxm::VertexElement& element = setup.layout->element[attribute.attribute];
        if (element.components != 0) {
            slot.offset = element.offset;
            slot.format = element.format;
            slot.components = element.components;
        } else {
            // Not in the vertex (only a fallback's position could be): the first word, which every vertex has.
            slot.offset = 0;
            slot.components = 1;
        }
    }
    void* created = backend_.create_vertex_program(id, patch);
    if (created != nullptr) {
        vertex_programs_.insert(key.a, key.b, created);
        ++stats_.vertex_programs;
    }
    return created;
}

void* ProgramCache::fragment_program(int32_t entry, const FragmentPatch& patch, bool approximated) {
    const uint64_t a = static_cast<uint64_t>(entry), b = patch_bits(patch);
    if (void* const* found = fragment_programs_.find(a, b)) return *found;
    uintptr_t id;
    if (fragment_programs_.full() || !registered(entry, &id)) return nullptr;
    void* created = backend_.create_fragment_program(id, patch);
    if (created != nullptr) {
        fragment_programs_.insert(a, b, created);
        ++stats_.fragment_programs;
        if (approximated) ++stats_.approximated_blends;
    }
    return created;
}

int32_t ProgramCache::trimmed_vertex(const DrawSetup& setup, uint16_t outputs, bool* wanted) const {
    *wanted = false;
    const ShaderRef& vertex = *setup.vertex;
    if (outputs == kAllOutputs || vertex.fallback || setup.whole_vertex) return -1;
    const int32_t variant =
        bank_.find(vertex.hash, ShaderStage::kVertex, ShaderVariant::kOutputs, vertex.mask, outputs);
    *wanted = variant < 0;
    return variant;
}

bool ProgramCache::programs_for(const DrawSetup& setup, DrawPrograms* out) {
    const ShaderRef& vertex = *setup.vertex;
    const ShaderRef& pixel = *setup.pixel;
    const bool noblur = setup.without_blur && pixel.noblur >= 0;
    int32_t fragment_entry = noblur ? pixel.noblur : pixel.full;
    const int32_t untested = noblur ? pixel.noblur_notest : pixel.notest;
    const bool without_test = setup.without_test && untested >= 0;
    if (without_test) fragment_entry = untested;
    // The same program without the texture scale, where the bank holds one and the draw allows it (scale_is_one).
    const int32_t unscaled = without_test ? pixel.noblur_notest_noscale : pixel.noblur_noscale;
    if (noblur && setup.without_scale && unscaled >= 0) fragment_entry = unscaled;
    bool approximated;
    const FragmentPatch patch = fragment_patch(*setup.state, setup.target, &approximated);

    // Everything either program depends on. Word a: the vertex entry (bits 0-31), its mask (32-47) and the form of
    // the vertices (48-63, vertex_form). Word b: the fragment entry (0-31), the patch (32-61), whole_vertex (62) and index32 (63). The vertex
    // program the pair takes follows from these: the fragment entry says which outputs word is read.
    const Key key{static_cast<uint64_t>(vertex.full) | static_cast<uint64_t>(vertex.mask) << 32 |
                      vertex_form(setup) << 48,
                  static_cast<uint64_t>(fragment_entry) | patch_bits(patch) << 32 |
                      static_cast<uint64_t>(setup.whole_vertex) << 62 |
                      static_cast<uint64_t>(setup.index32) << 63};
    if (key == last_key_) {
        ++stats_.last_used_hits;
        *out = last_;
        return true;
    }
    DrawPrograms programs;
    if (const DrawPrograms* found = pairs_.find(key.a, key.b)) {
        ++stats_.table_hits;
        programs = *found;
    } else {
        // The vertex program written for what this fragment program reads, where the bank holds one. The whole one
        // is always correct: it is drawn where there is none, and where the patcher refuses the trimmed one.
        const BankProgram fragment_info = program_at(fragment_entry);
        bool wanted;
        int32_t vertex_entry = trimmed_vertex(setup, fragment_info.outputs, &wanted);
        if (vertex_entry >= 0)
            programs.vertex = vertex_program(vertex_entry, vertex.mask, setup);
        programs.vertex_trimmed = programs.vertex != nullptr;
        if (!programs.vertex_trimmed) {
            vertex_entry = vertex.full;
            programs.vertex = vertex_program(vertex_entry, vertex.mask, setup);
        }
        programs.fragment = fragment_program(fragment_entry, patch, approximated);
        if (programs.vertex == nullptr || programs.fragment == nullptr) {
            ++stats_.failures;
            return false;
        }
        if (wanted && log_ != nullptr) log_->want(vertex.mask, vertex.hash, fragment_info.outputs);
        const BankProgram vertex_info = program_at(vertex_entry);
        programs.vertex_buffer_bytes = vertex_info.buffer_bytes;
        programs.pixel_buffer_bytes = fragment_info.buffer_bytes;
        programs.samplers = fragment_info.samplers;
        programs.cubes = fragment_info.cubes;
        programs.vertex_fallback = vertex.fallback;
        programs.pixel_fallback = pixel.fallback;
        programs.fragment_discards_or_writes_depth =
            (fragment_info.flags & (kProgramDiscards | kProgramWritesDepth)) != 0;
        // A full pair table costs two lookups a draw, nothing else: both programs are still cached.
        if (pairs_.insert(key.a, key.b, programs)) {
            stats_.trimmed_pairs += programs.vertex_trimmed;
            stats_.wanted_pairs += wanted;
        }
    }
    last_key_ = key;
    last_ = programs;
    *out = programs;
    return true;
}

}  // namespace jet2::gxm
