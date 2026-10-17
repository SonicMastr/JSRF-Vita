#include "gxm/m17/vita/program_cache_vita.h"

#include <cstdio>
#include <utility>

namespace rhi::gxm::m17::vita {

namespace {

// The most (vertex, fragment, blend, layout) combinations remembered. The number of distinct draw pairs is a few hundred
// on the census routes; the table is cleared, not evicted from, if it ever fills, since it only caches resolutions the
// component caches below it can reproduce.
constexpr size_t kMaxPairs = 4096;

std::string code_text(int code) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(code));
    return text;
}

// The pool a patcher error code means (Sony's gxm/error.h; shader_patcher.h says which allocation each callback serves).
const char* pool_name(int code) {
    switch (code) {
        case kErrorOutOfHostMemory: return "patcher host memory";
        case kErrorOutOfBufferMemory: return "patcher buffer memory";
        case kErrorOutOfVertexUsseMemory: return "vertex USSE memory";
        case kErrorOutOfFragmentUsseMemory: return "fragment USSE memory";
        default: return "patcher";
    }
}

SceGxmBlendFactor to_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::Zero: return SCE_GXM_BLEND_FACTOR_ZERO;
        case BlendFactor::One: return SCE_GXM_BLEND_FACTOR_ONE;
        case BlendFactor::SrcColor: return SCE_GXM_BLEND_FACTOR_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha: return SCE_GXM_BLEND_FACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case BlendFactor::DstColor: return SCE_GXM_BLEND_FACTOR_DST_COLOR;
        case BlendFactor::OneMinusDstColor: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case BlendFactor::SrcAlphaSaturate: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    }
    return SCE_GXM_BLEND_FACTOR_ZERO;   // rhi::validate refuses an invalid enum before a renderer runs
}

SceGxmBlendFunc to_function(const BlendKey& key) {
    if (!key.enabled) return SCE_GXM_BLEND_FUNC_NONE;
    switch (key.op) {
        case BlendOp::Add: return SCE_GXM_BLEND_FUNC_ADD;
        case BlendOp::Subtract: return SCE_GXM_BLEND_FUNC_SUBTRACT;
        case BlendOp::ReverseSubtract: return SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;
        case BlendOp::Min: return SCE_GXM_BLEND_FUNC_MIN;
        case BlendOp::Max: return SCE_GXM_BLEND_FUNC_MAX;
    }
    return SCE_GXM_BLEND_FUNC_NONE;
}

// The blend patched into a fragment program (SDK graphics guide 4.6). `key` is state_shadow.h's effective_blend, whose
// zero colour mask is already the ZERO/ONE ADD over all four channels, so no draw reaches here with a mask of 0.
SceGxmBlendInfo to_blend_info(const BlendKey& key) {
    SceGxmBlendInfo info{};
    // The RHI orders the colour mask R, G, B, A (bit 0 first); VitaSDK's SceGxmColorMask orders A, R, G, B.
    info.colorMask = static_cast<uint8_t>(((key.mask & 7) << 1) | ((key.mask >> 3) & 1));
    info.colorFunc = info.alphaFunc = to_function(key);
    info.colorSrc = to_factor(key.src);
    info.colorDst = to_factor(key.dst);
    info.alphaSrc = to_factor(key.alpha_src);
    info.alphaDst = to_factor(key.alpha_dst);
    return info;
}

// The cache key's part for a blend: every field BlendKey compares.
void append_blend(std::string& key, const BlendKey& blend) {
    key.push_back(char(blend.enabled));
    key.push_back(char(blend.mask));
    key.push_back(char(blend.op));
    key.push_back(char(blend.src));
    key.push_back(char(blend.dst));
    key.push_back(char(blend.alpha_src));
    key.push_back(char(blend.alpha_dst));
}

void append_bytes(std::string& key, const std::vector<uint8_t>& bytes) {
    key.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

const SceGxmProgramParameter* find_uniform(const SceGxmProgram* program, const char* name) {
    const SceGxmProgramParameter* parameter = sceGxmProgramFindParameterByName(program, name);
    return parameter && sceGxmProgramParameterGetCategory(parameter) == SCE_GXM_PARAMETER_CATEGORY_UNIFORM ? parameter
                                                                                                             : nullptr;
}

}  // namespace

ProgramCache::ProgramCache(Device& device, const BankView& bank, const ProgramCacheConfig& config, BackendStats& stats,
                           MissLog& misses, Log log)
    : device_(device), bank_(bank), config_(config), stats_(stats), misses_(misses), log_(std::move(log)) {}

ProgramCache::~ProgramCache() { shutdown(); }

void ProgramCache::log(const std::string& line) const {
    if (log_) log_(line);
}

bool ProgramCache::patcher_failed(const char* what, int code, std::string& err) {
    ++stats_.patcher_failures;
    char pools[160];
    std::snprintf(pools, sizeof pools, "allocated: host %u, buffer %u, vertex USSE %u, fragment USSE %u bytes",
                  sceGxmShaderPatcherGetHostMemAllocated(device_.patcher),
                  sceGxmShaderPatcherGetBufferMemAllocated(device_.patcher),
                  sceGxmShaderPatcherGetVertexUsseMemAllocated(device_.patcher),
                  sceGxmShaderPatcherGetFragmentUsseMemAllocated(device_.patcher));
    err = std::string("GXM patcher: ") + what + " failed with " + code_text(code) + " (" + pool_name(code) + "); " + pools;
    log(err);
    return false;
}

bool ProgramCache::register_program(const BankProgram& program, const char* what, SceGxmShaderPatcherId& id,
                                    std::string& err) {
    if (!program.gxp) {
        err = std::string("GXM bank: the ") + what + " program is absent";
        return false;
    }
    const SceGxmProgram* gxp = reinterpret_cast<const SceGxmProgram*>(program.gxp);
    const auto found = registered_.find(gxp);
    if (found != registered_.end()) {
        id = found->second;
        return true;
    }
    // A registered program must stay in memory until it is unregistered, and the GPU reads it through the patcher: it has
    // to be inside the bank block the renderer keeps resident (spec M17-D3, D10).
    const uint8_t* base = static_cast<const uint8_t*>(device_.bank.base);
    if (!base || program.gxp < base || program.gxp + program.size > base + device_.bank.bytes) {
        err = std::string("GXM bank: the ") + what + " program is not resident in Device::bank";
        return false;
    }
    const int checked = sceGxmProgramCheck(gxp);
    if (checked < 0) {
        err = std::string("GXM bank: the ") + what + " program is not a valid GXP (sceGxmProgramCheck " +
              code_text(checked) + ")";
        return false;
    }
    const int registered = sceGxmShaderPatcherRegisterProgram(device_.patcher, gxp, &id);
    if (registered < 0) return patcher_failed("register program", registered, err);
    registered_.emplace(gxp, id);
    return true;
}

PatchedVertex* ProgramCache::patch_vertex(const BankProgram& bank_program, const VertexInputs& inputs,
                                          const char* what, std::string& err) {
    SceGxmShaderPatcherId id = nullptr;
    if (!register_program(bank_program, what, id, err)) return nullptr;
    const SceGxmProgram* gxp = reinterpret_cast<const SceGxmProgram*>(bank_program.gxp);

    SceGxmVertexAttribute attributes[SCE_GXM_MAX_VERTEX_ATTRIBUTES];
    unsigned attribute_count = 0;
    for (const VertexInput& input : inputs.inputs) {
        // psp2cgc numbers the registers of the attributes it keeps in declaration order, so the register comes from
        // reflection (fixed_vertex_cg.h). A name the program lacks is an input the compiler stripped: not bound.
        const std::string name = input_parameter_name(inputs.kind, input.id);
        const SceGxmProgramParameter* parameter = sceGxmProgramFindParameterByName(gxp, name.c_str());
        if (!parameter) continue;
        if (sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
            attribute_count == SCE_GXM_MAX_VERTEX_ATTRIBUTES) {
            err = std::string("GXM bank: ") + what + " parameter " + name + " is not a bindable attribute";
            return nullptr;
        }
        SceGxmVertexAttribute& attribute = attributes[attribute_count++];
        attribute.streamIndex = input.stream;
        attribute.offset = input.offset;
        attribute.format = uint8_t(input.format == InputFormat::U8N ? SCE_GXM_ATTRIBUTE_FORMAT_U8N
                                                                   : SCE_GXM_ATTRIBUTE_FORMAT_F32);
        // The program may reflect a float or float2 as four components (psp2cgc 3.5.0); the patcher pads the rest.
        attribute.componentCount = input.components;
        attribute.regIndex = uint16_t(sceGxmProgramParameterGetResourceIndex(parameter));
    }
    // Stream 0 is the draw's vertices; stream 1, when used, is the constant block (stride 0, SDK graphics guide).
    const SceGxmVertexStream streams[2] = {{inputs.stride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT},
                                           {0, SCE_GXM_INDEX_SOURCE_INDEX_16BIT}};
    const unsigned stream_count = inputs.stream_count();
    SceGxmVertexProgram* program = nullptr;
    const int created = sceGxmShaderPatcherCreateVertexProgram(device_.patcher, id, attributes, attribute_count, streams,
                                                               stream_count, &program);
    if (created < 0) {
        patcher_failed("create vertex program", created, err);
        return nullptr;
    }

    PatchedVertex& patched = vertex_store_.emplace_back();
    patched.id = next_id_++;
    patched.program = program;
    patched.gxp = gxp;
    patched.stream_count = stream_count;
    if (inputs.kind == InputKind::Nv2a) {
        // The per-draw scalars of the NV2A wrapper (nv2a_vertex_cg.h). The compiler strips the ones a program never reads.
        patched.nv_target = find_uniform(gxp, "nv_target");
        patched.nv_texture_scale01 = find_uniform(gxp, "nv_texture_scale01");
        patched.nv_texture_scale23 = find_uniform(gxp, "nv_texture_scale23");
        patched.nv_special = find_uniform(gxp, "nv_special");
    }
    ++stats_.vertex_programs_patched;
    return &patched;
}

PatchedFragment* ProgramCache::patch_fragment(const BankProgram& bank_program, const BlendKey* blend, const char* what,
                                              std::string& err) {
    SceGxmShaderPatcherId id = nullptr;
    if (!register_program(bank_program, what, id, err)) return nullptr;
    SceGxmBlendInfo info{};
    const SceGxmBlendInfo* blend_info = nullptr;
    if (blend) {
        info = to_blend_info(*blend);
        blend_info = &info;
    }
    // The target is RGBA8 (UCHAR4), blending and masking need it (SDK shader_patcher.h). No vertex program is linked:
    // every vertex program writes its TEXCOORD outputs from 0 without a gap (spec M17-D9).
    SceGxmFragmentProgram* program = nullptr;
    const int created = sceGxmShaderPatcherCreateFragmentProgram(device_.patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                                 SCE_GXM_MULTISAMPLE_NONE, blend_info, nullptr, &program);
    if (created < 0) {
        patcher_failed("create fragment program", created, err);
        return nullptr;
    }
    PatchedFragment& patched = fragment_store_.emplace_back();
    patched.id = next_id_++;
    patched.program = program;
    ++stats_.fragment_programs_patched;
    return &patched;
}

const ProgramCache::VertexSlot& ProgramCache::vertex_for(const VertexProgramKey& key, const VertexInputs& inputs) {
    std::string name = "V";
    append_bytes(name, encode_key(key));
    append_bytes(name, inputs.encode());
    const auto found = vertices_.find(name);
    if (found != vertices_.end()) return found->second;

    VertexSlot slot;
    if (vertex_live_ >= config_.max_vertex_programs) {
        slot.error = "GXM patcher: the patched vertex program cache is full (" +
                     std::to_string(config_.max_vertex_programs) + " programs); raise ProgramCacheConfig";
        if (!vertex_full_logged_) {
            vertex_full_logged_ = true;
            log(slot.error);
        }
    } else {
        const BankProgram program = bank_.lookup(key);
        if (!program.gxp) {
            slot.error = "GXM bank: no vertex program for " + key_text(key);
        } else {
            slot.program = patch_vertex(program, inputs, "vertex", slot.error);
            if (slot.program) {
                ++vertex_live_;
                slot.program->bounded_nv2a = key.family == Family::Nv2aVertex && key.lowering == Lowering::Bounded;
            }
        }
    }
    return vertices_.emplace(std::move(name), std::move(slot)).first->second;
}

const ProgramCache::FragmentSlot& ProgramCache::fragment_for(const FragmentProgramKey& key, const BlendKey& blend) {
    std::string name = "F";
    append_bytes(name, encode_key(key));
    append_blend(name, blend);
    const auto found = fragments_.find(name);
    if (found != fragments_.end()) return found->second;

    FragmentSlot slot;
    if (fragment_live_ >= config_.max_fragment_programs) {
        slot.error = "GXM patcher: the patched fragment program cache is full (" +
                     std::to_string(config_.max_fragment_programs) + " programs); raise ProgramCacheConfig";
        if (!fragment_full_logged_) {
            fragment_full_logged_ = true;
            log(slot.error);
        }
    } else {
        const BankProgram program = bank_.lookup(key);
        if (!program.gxp) {
            slot.error = "GXM bank: no fragment program for " + key_text(key);
        } else {
            slot.program = patch_fragment(program, &blend, "fragment", slot.error);
            if (slot.program) ++fragment_live_;
        }
    }
    return fragments_.emplace(std::move(name), std::move(slot)).first->second;
}

const ProgramCache::FragmentSlot& ProgramCache::magenta_for(const BlendKey& blend) {
    std::string name = "M";
    append_blend(name, blend);
    const auto found = fragments_.find(name);
    if (found != fragments_.end()) return found->second;
    // The magenta program is one repository-source program per blend; like the synthetic pairs it does not count against
    // the bank-key cache bound.
    FragmentSlot slot;
    slot.program = patch_fragment(bank_.synthetic_program(SyntheticProgram::MagentaFragment), &blend, "magenta fragment",
                                  slot.error);
    return fragments_.emplace(std::move(name), std::move(slot)).first->second;
}

ProgramCache::PairSlot ProgramCache::build_pair(const DrawKeys& keys, const VertexInputs& inputs, const BlendKey& blend) {
    PairSlot slot;
    const Resolved resolved = resolve_draw(keys, bank_, config_.fail_on_miss, misses_);
    slot.programs.resolution = resolved.resolution;
    if (resolved.resolution == Resolution::Fail) {
        // Name the key that has no program: the vertex program when neither it nor its strict fallback is in the bank,
        // otherwise the fragment program (a strict run fails on any miss).
        const bool vertex_missing = !bank_.lookup(keys.vertex).gxp &&
                                    (!keys.strict_fallback || !bank_.lookup(*keys.strict_fallback).gxp);
        slot.error = vertex_missing ? "GXM bank: no vertex program for " + key_text(keys.vertex)
                                    : "GXM bank: strict run missed the fragment program " + key_text(keys.fragment);
        return slot;
    }
    const VertexProgramKey& vertex_key = resolved.strict_vertex ? *keys.strict_fallback : keys.vertex;
    const VertexSlot& vertex = vertex_for(vertex_key, inputs);
    if (!vertex.program) {
        slot.error = vertex.error;
        return slot;
    }
    const bool magenta = resolved.resolution == Resolution::Magenta;
    const FragmentSlot& fragment = magenta ? magenta_for(blend) : fragment_for(keys.fragment, blend);
    if (!fragment.program) {
        slot.error = fragment.error;
        return slot;
    }
    slot.programs.vertex = vertex.program;
    slot.programs.fragment = fragment.program;
    slot.programs.magenta = magenta;
    slot.ok = true;
    return slot;
}

const ProgramCache::PairSlot& ProgramCache::pair_for(const DrawKeys& keys, const VertexInputs& inputs,
                                                     const BlendKey& blend) {
    // Every part is self-delimiting or fixed-size, so the concatenation is unambiguous: the full key, never a hash alone.
    std::string name;
    append_bytes(name, encode_key(keys.vertex));
    name.push_back(char(keys.strict_fallback.has_value()));
    append_bytes(name, encode_key(keys.fragment));
    append_blend(name, blend);
    append_bytes(name, inputs.encode());
    const auto found = pairs_.find(name);
    if (found != pairs_.end()) return found->second;
    if (pairs_.size() >= kMaxPairs) {
        pairs_.clear();
        recent_.valid = false;
    }
    return pairs_.emplace(std::move(name), build_pair(keys, inputs, blend)).first->second;
}

bool ProgramCache::resolve(const DrawKeys& keys, const VertexInputs& inputs, const BlendKey& blend, DrawPrograms& out,
                           std::string& err) {
    const PairSlot* slot = nullptr;
    // Consecutive draws mostly repeat the previous draw's programs (a third of the heavy scene's draws change program,
    // M17-D4), so compare against the last answer before building and hashing a key.
    if (recent_.valid && keys.vertex == recent_.keys.vertex && keys.fragment == recent_.keys.fragment &&
        keys.strict_fallback.has_value() == recent_.keys.strict_fallback.has_value() && blend == recent_.blend &&
        inputs == recent_.inputs) {
        slot = recent_.slot;
    } else {
        slot = &pair_for(keys, inputs, blend);
        recent_.keys = keys;
        recent_.inputs = inputs;
        recent_.blend = blend;
        recent_.slot = slot;
        recent_.valid = true;
    }
    count_resolution(stats_, slot->programs.resolution);
    if (!slot->ok) {
        err = slot->error;
        return false;
    }
    out = slot->programs;
    return true;
}

bool ProgramCache::initialize(std::string& err) {
    const struct {
        SyntheticProgram vertex, fragment;
        VertexInputs inputs;
        SyntheticPrograms* result;
        const char* name;
    } pairs[] = {
        {SyntheticProgram::PresentVertex, SyntheticProgram::PresentFragment, present_vertex_inputs(), &present_, "present"},
        {SyntheticProgram::ClearVertex, SyntheticProgram::ClearFragment, clear_vertex_inputs(), &clear_, "clear"},
    };
    for (const auto& pair : pairs) {
        // No blend: the present stores the back buffer's alpha as is, and a clear writes all four channels (M17-D4a, D13).
        PatchedVertex* vertex = patch_vertex(bank_.synthetic_program(pair.vertex), pair.inputs, pair.name, err);
        if (!vertex) return false;
        PatchedFragment* fragment = patch_fragment(bank_.synthetic_program(pair.fragment), nullptr, pair.name, err);
        if (!fragment) return false;
        *pair.result = SyntheticPrograms{vertex, fragment};
    }
    // The magenta program is registered now so that a bank lacking its registration fails at start, not in a frame.
    SceGxmShaderPatcherId magenta = nullptr;
    return register_program(bank_.synthetic_program(SyntheticProgram::MagentaFragment), "magenta fragment", magenta, err);
}

void ProgramCache::shutdown() {
    if (shut_down_) return;
    shut_down_ = true;
    recent_.valid = false;
    if (!device_.patcher) return;
    // SDK graphics guide 4.6 and 11.3: a program is released only when it is no longer set on the context ("set a
    // different program or NULL"; NULL is allowed to release all programs, 4.7). The GPU is idle already: the caller
    // ran finish_device first.
    if (device_.context) {
        sceGxmSetVertexProgram(device_.context, nullptr);
        sceGxmSetFragmentProgram(device_.context, nullptr);
    }
    for (PatchedVertex& vertex : vertex_store_)
        if (vertex.program) (void)sceGxmShaderPatcherReleaseVertexProgram(device_.patcher, vertex.program);
    for (PatchedFragment& fragment : fragment_store_)
        if (fragment.program) (void)sceGxmShaderPatcherReleaseFragmentProgram(device_.patcher, fragment.program);
    for (const auto& entry : registered_) (void)sceGxmShaderPatcherUnregisterProgram(device_.patcher, entry.second);
    registered_.clear();
    vertex_store_.clear();
    fragment_store_.clear();
    vertices_.clear();
    fragments_.clear();
    pairs_.clear();
    present_ = clear_ = SyntheticPrograms{};
}

}  // namespace rhi::gxm::m17::vita
