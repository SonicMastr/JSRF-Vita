// A desktop timing of the gxm renderer's per-draw work on the render thread (spec M17-D4's budget; K1 of the M17 device
// bring-up, notes/2026-10-17-m17-gxm-spikes.md "Device bring-up"). Not a test: it prints nanoseconds per draw and checks
// nothing. Built only on request: `cmake --build --preset <preset> --target gxm_draw_bench`.
//
// It runs a synthetic heavy-scene frame through the portable parts the Vita DrawEmitter calls for each draw, in the
// emitter's order, two ways, and times each step:
//   legacy     the bring-up's order (before K1): every draw's keys first (KeyDeriver::derive, its FVL scan of the arena
//              and the certificate), then per draw the program cache's string-keyed lookup (ProgramCache::resolve as it
//              was, replicated here because the cache itself calls libgxm), memcpy into the slot, the uniform blocks;
//   current    the emitter's order now (draw_vita.h): the vertex run copied with the FVL proof in the same pass
//              (VertexBoundsScan::copy_bounded, resolve_lowering_proved), KeyDeriver::derive_ids, the inputs and pair
//              ids (IdMap, as ProgramCache does), copy_run, the uniform blocks.
// Steps:
//   lowering   VertexDrawData::resolve_lowering over the frame arena (legacy only: current proves inside "copies")
//   keys       derive / derive_ids, the opaque-alpha certificate included ("certificate" times it on its own as well)
//   resolve    the vertex inputs and the program pair
//   copies     the vertex and index runs copied into a frame slot (a host buffer here, uncached memory on the Vita)
//   uniforms   UniformPlanner's blocks, copied into the slot when not reused, and the default-buffer decision
//   rest       plan_geometry, the 64,000-index check and the state shadow's diff and apply
//
// The frame follows the census of the heavy scene (fast_route213 frames 1171-1441, spikes note "Census"): 584 draws, of
// them 244 NV2A (20 programs, most relative-addressed with 3,072 bytes of constants, ~136 vertices of 36 bytes, every
// one deferred as FVL builds record them), 320 fixed-function (~400 vertices of 24 or 28 bytes, an eighth of them the
// opaque two-texture material) and 20 pre-transformed; about a third of transitions change program and three quarters
// change texture; 5.1 MiB of vertex and index runs. The numbers are host numbers: the Vita's Cortex-A9 is many times
// slower and its frame slots are uncached, so only the ratios between steps and between versions carry over.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include <rhi/rhi.h>
#include <rhi/vertex_payload.h>

#include <rhi/vertex_bounds.h>

#include "gxm/m17/geometry_plan.h"
#include "gxm/m17/key_table.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/uniform_plan.h"
#include "gxm/m17/vertex_inputs.h"
#include "opaque_alpha.h"
#include "../../tests/xshader/microcode_builder.h"

namespace {

using namespace rhi;
using namespace rhi::gxm::m17;
using rhi::gxm::BlendKey;
namespace xt = xshader_test;
using Clock = std::chrono::steady_clock;

constexpr int kDraws = 584, kNv2aDraws = 244, kPreTransformedDraws = 20;
constexpr int kPrograms = 20, kTextures = 64;
constexpr int kWarmupFrames = 20, kTimedFrames = 200;

// ---- the synthetic scene ----

// An NV2A program of `length` four-component products, the XDK fix-up at the end. A relative-addressed program reads
// c[a0.x + n] after an ARL, so its lowering binds all 192 constant registers (3,072 bytes a draw). `tag` makes each
// program's words distinct.
std::vector<uint32_t> program_words(int tag, int length, bool relative) {
    std::vector<std::array<uint32_t, 4>> instructions;
    if (relative) {
        xt::Fields arl;
        arl.mac = xt::kMacArl;
        arl.a_mux = xt::kMuxInput;
        arl.input = 3;
        arl.a_swizzle = xt::kXXXX;
        instructions.push_back(xt::encode(arl));
    }
    for (int i = 0; i < length; ++i) {
        xt::Fields dp4;
        dp4.mac = xt::kMacDp4;
        dp4.constant = uint32_t((tag * 7 + i) % 90 + 96);
        dp4.a_mux = xt::kMuxInput;
        dp4.input = uint32_t(i % 3);
        dp4.b_mux = xt::kMuxConstant;
        dp4.relative = relative && i % 4 == 0 ? 1 : 0;
        dp4.mac_mask = uint32_t(8 >> (i % 4));
        dp4.out_temp = uint32_t(i % 2 == 0 ? 12 : 1);   // r12 is oPos's shadow, read by the fix-up
        instructions.push_back(xt::encode(dp4));
    }
    xt::Fields colour;
    colour.mac = xt::kMacMov;
    colour.a_mux = xt::kMuxInput;
    colour.input = 3;
    colour.out_mask = 15;
    colour.out_address = xt::output_address(3);   // oD0
    instructions.push_back(xt::encode(colour));
    xt::Fields texture = colour;
    texture.input = 2;
    texture.out_mask = 12;
    texture.out_address = xt::output_address(9);  // oT0.xy
    instructions.push_back(xt::encode(texture));
    instructions.push_back(xt::kFixupMul);
    instructions.push_back(xt::kFixupMad);
    std::vector<uint32_t> words = {uint32_t(instructions.size()) << 16 | 0x2078};
    for (const auto& ins : instructions) words.insert(words.end(), ins.begin(), ins.end());
    return words;
}

struct Scene {
    std::vector<std::shared_ptr<const VertexProgramSnapshot>> programs;
    float constants[192][4] = {};
};

Scene make_scene() {
    Scene scene;
    xshader::VertexGlslLimits limits;
    // As xd3d8 records them (shaders.cpp): the whole 192-register file, relative reads allowed, the four declared
    // inputs v0-v3, and FVL's bounded lowering built beside the strict one.
    limits.constants = 192;
    limits.relative_constants = true;
    limits.declared_inputs = 0xF;
    limits.arithmetic = xshader::VertexArithmetic::Bounded;
    for (int p = 0; p < kPrograms; ++p) {
        const std::vector<uint32_t> words = program_words(p, 30 + p * 4, p % 10 != 0);
        std::string reason;
        auto snapshot = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
        if (!snapshot) {
            std::fprintf(stderr, "program %d: %s\n", p, reason.c_str());
            std::exit(1);
        }
        scene.programs.push_back(std::move(snapshot));
    }
    for (int r = 0; r < 192; ++r)
        for (int c = 0; c < 4; ++c) scene.constants[r][c] = float((r * 4 + c) % 17) * 0.25f;
    return scene;
}

// Frame 0 creates the textures (opaque RGBA8, one level), as the game's first frame would.
void add_textures(FrameList& frame) {
    for (TextureId id = 1; id <= kTextures; ++id) {
        frame.create_texture(id, TextureDesc{TextureFormat::RGBA8, 16, 16, 1, TextureUsage::Sampled});
        std::vector<uint8_t> texels(16 * 16 * 4, 255);
        frame.update_texture(id, 0, texels.data(), texels.size());
    }
}

// Indices 0, 1, 2, 2, 1, 3, ... over `vertices` vertices: a triangle list that reads every vertex.
ArenaRange append_indices(FrameList& frame, uint32_t vertices, uint32_t& count) {
    std::vector<uint16_t> indices;
    for (uint32_t v = 0; v + 2 < vertices; v += 2) {
        indices.insert(indices.end(), {uint16_t(v), uint16_t(v + 1), uint16_t(v + 2)});
        indices.insert(indices.end(), {uint16_t(v + 2), uint16_t(v + 1), uint16_t(v + 3 < vertices ? v + 3 : v)});
    }
    count = uint32_t(indices.size());
    return frame.append(indices.data(), indices.size() * 2);
}

// Floats of moderate size; `wild` puts one value past 2^24 into the run, which sends an FVL draw to the strict program.
void fill_floats(uint8_t* bytes, size_t size, std::mt19937& random, bool wild) {
    std::uniform_real_distribution<float> value(-100.0f, 100.0f);
    for (size_t at = 0; at + 4 <= size; at += 4) {
        const float f = value(random);
        std::memcpy(bytes + at, &f, 4);
    }
    if (wild && size >= 4) {
        const float big = 1e30f;
        std::memcpy(bytes + (size / 8) * 4, &big, 4);
    }
}

DrawCall nv2a_draw(FrameList& frame, const Scene& scene, int program, std::mt19937& random) {
    DrawCall draw;
    draw.program.vertex = VertexMode::Nv2a;
    draw.program.combiners = true;
    draw.program.combiner_textures = 1;
    draw.combiner.stage_count = 1;
    draw.combiner.texture_modes[0] = 1;   // PROJECT2D
    draw.combiner.rgb_inputs[0] = 0x08040000u | uint32_t(program % 3);
    // The layout is compact: attribute i feeds the i-th register the program declares (v0, v1, v2, v3).
    const auto& declared = scene.programs[size_t(program)]->lowered().inputs;
    draw.layout.stride = 36;
    const AttribType types[4] = {AttribType::Float3, AttribType::Float3, AttribType::Float2, AttribType::UByte4Norm};
    const uint16_t offsets[4] = {0, 12, 24, 32};
    draw.layout.count = uint8_t(std::min<size_t>(declared.size(), 4));
    for (uint8_t i = 0; i < draw.layout.count; ++i)
        draw.layout.attributes[i] = VertexAttribute{AttribSlot(i), types[i], offsets[i]};
    const uint32_t vertices = 100 + random() % 72;
    std::vector<uint8_t> bytes(size_t(vertices) * draw.layout.stride);
    fill_floats(bytes.data(), bytes.size(), random, random() % 20 == 0);
    draw.vertices = frame.append(bytes.data(), bytes.size());
    draw.indices = append_indices(frame, vertices, draw.count);
    std::string reason;
    draw.vertex_data = VertexDrawData::create_deferred(scene.programs[size_t(program)], scene.constants, 640, 480,
                                                       16777215.0f, reason, 1 + random() % 4);
    draw.textures[0].texture = 1 + random() % kTextures;
    return draw;
}

// The opaque two-texture material (opaque_alpha.cpp opaque_stage_material) in the 28-byte packed layout the census
// found, or a plain one-stage draw in the 24-byte layout.
DrawCall fixed_draw(FrameList& frame, bool material, std::mt19937& random) {
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = CompareFunc::Greater;
    draw.pixel_uniforms.alpha_ref = 0.25f;
    for (int i : {0, 5, 10, 15}) draw.vertex_uniforms.world_view_proj[i] = 1;
    draw.vertex_uniforms.world_view_proj[11] = 0.001f;
    auto& stage0 = draw.program.stages[0];
    stage0.color_op = stage0.alpha_op = StageOp::Modulate;
    stage0.color_arg1 = stage0.alpha_arg1 = StageArg::Texture;
    stage0.color_arg2 = stage0.alpha_arg2 = StageArg::Diffuse;
    uint32_t vertices = 300 + random() % 200;
    if (material) {
        draw.program.tex_source[1] = TexSource::UV1;
        auto& stage1 = draw.program.stages[1];
        stage1 = stage0;
        stage1.color_arg2 = stage1.alpha_arg2 = StageArg::Current;
        draw.layout.stride = 28;
        draw.layout.count = 3;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
        draw.layout.attributes[1] = {AttribSlot::Tex0, AttribType::Float2, 12};
        draw.layout.attributes[2] = {AttribSlot::Tex1, AttribType::Float2, 20};
        draw.textures[1].texture = 1 + random() % kTextures;
    } else {
        draw.layout.stride = 24;
        draw.layout.count = 3;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
        draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::UByte4Norm, 12};
        draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float2, 16};
    }
    std::vector<uint8_t> bytes(size_t(vertices) * draw.layout.stride);
    std::uniform_real_distribution<float> position(-50.0f, 50.0f), uv(0.0f, 4.0f);
    for (uint32_t v = 0; v < vertices; ++v) {
        uint8_t* at = bytes.data() + size_t(v) * draw.layout.stride;
        const float xyz[3] = {position(random), position(random), position(random) + 100.0f};
        std::memcpy(at, xyz, sizeof xyz);
        const float uvs[4] = {uv(random), uv(random), uv(random), uv(random)};
        if (material) {
            std::memcpy(at + 12, uvs, sizeof uvs);
        } else {
            const uint8_t colour[4] = {200, 100, 50, 255};
            std::memcpy(at + 12, colour, 4);
            std::memcpy(at + 16, uvs, 8);
        }
    }
    draw.vertices = frame.append(bytes.data(), bytes.size());
    draw.indices = append_indices(frame, vertices, draw.count);
    draw.textures[0].texture = 1 + random() % kTextures;
    return draw;
}

DrawCall pretransformed_draw(FrameList& frame, std::mt19937& random) {
    DrawCall draw;
    draw.program.vertex = VertexMode::PreTransformed;
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.program.stages[0].alpha_op = StageOp::SelectArg1;
    draw.layout.stride = 24;
    draw.layout.count = 2;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    draw.layout.attributes[1] = {AttribSlot::Tex0, AttribType::Float2, 16};
    std::vector<uint8_t> bytes(4 * 24);
    fill_floats(bytes.data(), bytes.size(), random, false);
    draw.vertices = frame.append(bytes.data(), bytes.size());
    draw.prim = Prim::TriangleStrip;
    draw.count = 4;
    draw.textures[0].texture = 1 + random() % kTextures;
    return draw;
}

// One heavy-scene frame. Draws come in runs of one program, as the game sorts them: a third of transitions change
// program (spikes note, census: 32.9%).
FrameList make_frame(const Scene& scene, uint64_t number, std::mt19937& random) {
    FrameList frame;
    frame.reserve(6u << 20, kDraws);
    frame.begin_frame(number);
    if (number == 0) add_textures(frame);
    frame.begin_pass(Target::Backbuffer, ClearOp{});
    int nv2a_left = kNv2aDraws, pre_left = kPreTransformedDraws, fixed_left = kDraws - kNv2aDraws - kPreTransformedDraws;
    int program = 0, kind = 0;
    for (int i = 0; i < kDraws; ++i) {
        if (i == 0 || random() % 3 == 0) {   // a program change: another kind or another NV2A program
            program = int(random() % kPrograms);
            const int pick = int(random() % uint32_t(nv2a_left + pre_left + fixed_left));
            kind = pick < nv2a_left ? 0 : pick < nv2a_left + pre_left ? 1 : 2;
        }
        if (kind == 0 && nv2a_left == 0) kind = fixed_left ? 2 : 1;
        if (kind == 1 && pre_left == 0) kind = fixed_left ? 2 : 0;
        if (kind == 2 && fixed_left == 0) kind = nv2a_left ? 0 : 1;
        if (kind == 0) {
            frame.draw(nv2a_draw(frame, scene, program, random));
            --nv2a_left;
        } else if (kind == 1) {
            frame.draw(pretransformed_draw(frame, random));
            --pre_left;
        } else {
            frame.draw(fixed_draw(frame, program % 8 == 0, random));
            --fixed_left;
        }
    }
    frame.end_pass();
    frame.present();
    return frame;
}

// ---- the program cache's lookup as ProgramCache::resolve does it (program_cache_vita.cpp) ----

void append_blend(std::string& key, const BlendKey& blend) {
    for (const int byte : {int(blend.enabled), int(blend.mask), int(blend.op), int(blend.src), int(blend.dst),
                           int(blend.alpha_src), int(blend.alpha_dst)})
        key.push_back(char(byte));
}
void append_bytes(std::string& key, const std::vector<uint8_t>& bytes) {
    key.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

class StringKeyedCache {
public:
    // The answer: an id per pair (the real cache's PairSlot holds patched programs).
    uint32_t resolve(const DrawKeys& keys, const VertexInputs& inputs, const BlendKey& blend) {
        if (recent_valid_ && keys.vertex == recent_.vertex && keys.fragment == recent_.fragment &&
            keys.strict_fallback.has_value() == recent_.strict_fallback.has_value() && blend == recent_blend_ &&
            inputs == recent_inputs_)
            return recent_answer_;
        std::string name;
        append_bytes(name, encode_key(keys.vertex));
        name.push_back(char(keys.strict_fallback.has_value()));
        append_bytes(name, encode_key(keys.fragment));
        append_blend(name, blend);
        append_bytes(name, inputs.encode());
        auto found = pairs_.find(name);
        if (found == pairs_.end()) {
            // build_pair: the component caches, keyed the same way.
            std::string vertex = "V";
            append_bytes(vertex, encode_key(keys.vertex));
            append_bytes(vertex, inputs.encode());
            vertices_.emplace(vertex, uint32_t(vertices_.size()));
            std::string fragment = "F";
            append_bytes(fragment, encode_key(keys.fragment));
            append_blend(fragment, blend);
            fragments_.emplace(fragment, uint32_t(fragments_.size()));
            found = pairs_.emplace(std::move(name), uint32_t(pairs_.size() + 1)).first;
        }
        recent_ = keys;
        recent_inputs_ = inputs;
        recent_blend_ = blend;
        recent_answer_ = found->second;
        recent_valid_ = true;
        return recent_answer_;
    }

private:
    std::unordered_map<std::string, uint32_t> pairs_, vertices_, fragments_;
    bool recent_valid_ = false;
    DrawKeys recent_;
    VertexInputs recent_inputs_;
    BlendKey recent_blend_;
    uint32_t recent_answer_ = 0;
};

// ---- the emitter's per-draw sequence (draw_vita.cpp DrawEmitter::draw), with libgxm calls left out ----

struct StepTimes {
    double lowering = 0, keys = 0, certificate = 0, resolve = 0, copies = 0, uniforms = 0, rest = 0;
};

class LegacyPipeline {
public:
    explicit LegacyPipeline(std::vector<uint8_t>& slot) : slot_(slot) {}

    void run(const FrameList& frame, StepTimes& t) {
        slot_used_ = 0;
        uniforms_.restart_reuse();
        Clock::time_point at = Clock::now();
        const auto lap = [&](double& step) {
            const Clock::time_point now = Clock::now();
            step += std::chrono::duration<double, std::nano>(now - at).count();
            at = now;
        };

        // The renderer's step 4: the uploads, then every draw's keys, before the scenes.
        deriver_.apply_uploads(frame);
        for (const DrawCall& draw : frame.draws())
            if (draw.vertex_data && draw.layout.stride)
                draw.vertex_data->resolve_lowering(frame.arena().data() + draw.vertices.offset,
                                                   draw.vertices.size / draw.layout.stride, draw.layout);
        lap(t.lowering);
        // The certificate on its own (KeyDeriver::alpha_certified's vertex scan, for the draws whose material passes).
        size_t certified = 0;
        for (const DrawCall& draw : frame.draws())
            if (detail::opaque_stage_material(draw)) certified += detail::opaque_stage_vertices(frame.arena(), draw);
        lap(t.certificate);
        keys_.clear();
        for (const DrawCall& draw : frame.draws()) keys_.push_back(deriver_.derive(frame, draw, false));
        lap(t.keys);
        certified_ += certified;

        for (size_t i = 0; i < frame.draws().size(); ++i) {
            const DrawCall& call = frame.draws()[i];
            const DrawKeys& keys = keys_[i];
            const VertexInputs& inputs = inputs_for(call, keys);
            const uint32_t pair = cache_.resolve(keys, inputs, effective_blend(call.pipeline));
            lap(t.resolve);

            const GeometryPlan plan = plan_geometry(call);
            const bool indexed = call.indices.size != 0;
            uint32_t offending = 0;
            const bool within = !indexed || indices_within_limit(frame, call, &offending);
            lap(t.rest);

            size_t vertex_bytes = call.vertices.size;
            if (!indexed) vertex_bytes = std::min(vertex_bytes, (size_t(call.first) + call.count) * call.layout.stride);
            uint8_t* vertices = copy(frame.arena().data() + call.vertices.offset, vertex_bytes);
            if (plan.source == IndexSource::ArenaIndices)
                copy(frame.arena().data() + call.indices.offset + call.first * 2u, plan.arena_index_bytes);
            lap(t.copies);

            const void* vertex_buffer = nullptr;
            if (call.program.vertex == VertexMode::Nv2a) vertex_buffer = block(uniforms_.nv2a_constants(*call.vertex_data), 0);
            else if (call.program.vertex == VertexMode::FixedFunction) vertex_buffer = block(uniforms_.fixed_block(call.vertex_uniforms), 1);
            const void* fragment_buffer = block(uniforms_.fragment_block(keys.fragment, call), 2);
            float target[4] = {640, 480, 16777215.0f, 0};
            const bool reserve = uniforms_.default_needs_reserve(pair, DefaultValues::from_floats(target, 4), i == 0,
                                                                 DefaultStage::Vertex);
            lap(t.uniforms);

            BoundState wanted;
            wanted.vertex_program = pair & 0xFFFF;
            wanted.fragment_program = pair >> 16 | 1;
            wanted.stream_base[0] = uint64_t(reinterpret_cast<uintptr_t>(vertices));
            wanted.vertex_buffer[0] = uint64_t(reinterpret_cast<uintptr_t>(vertex_buffer));
            wanted.fragment_buffer[0] = uint64_t(reinterpret_cast<uintptr_t>(fragment_buffer));
            for (int stage = 0; stage < 4; ++stage) wanted.texture[stage] = call.textures[stage].texture;
            set_raster_fields(wanted, call, call.viewport, true);
            const Delta delta = shadow_.diff(wanted);
            if (!delta.empty()) shadow_.apply(delta);
            sink_ += uint64_t(within) + uint64_t(reserve) + plan.splits.size();
            lap(t.rest);
        }
        deriver_.apply_destroys(frame);
    }

    uint64_t sink() const { return sink_ + certified_; }

private:
    const VertexInputs& inputs_for(const DrawCall& call, const DrawKeys& keys) {
        const bool nv2a = call.program.vertex == VertexMode::Nv2a;
        const bool same = memo_valid_ && memo_mode_ == call.program.vertex && memo_layout_ == call.layout &&
                          (nv2a ? memo_snapshot_ == call.vertex_data->shader_snapshot() : memo_fixed_ == keys.vertex.fixed);
        if (!same) {
            std::string reason;
            if (nv2a) nv2a_vertex_inputs(call.vertex_data->shader(), call.layout, memo_inputs_, reason);
            else fixed_vertex_inputs(keys.vertex.fixed, call.layout, memo_inputs_, reason);
            memo_mode_ = call.program.vertex;
            memo_layout_ = call.layout;
            memo_snapshot_ = nv2a ? call.vertex_data->shader_snapshot() : nullptr;
            memo_fixed_ = keys.vertex.fixed;
            memo_valid_ = true;
        }
        return memo_inputs_;
    }

    uint8_t* copy(const uint8_t* source, size_t bytes) {
        slot_used_ = (slot_used_ + 63) / 64 * 64;
        uint8_t* at = slot_.data() + slot_used_;
        std::memcpy(at, source, bytes);
        slot_used_ += bytes;
        return at;
    }

    const void* block(const Block& planned, int kind) {
        if (planned.bytes == 0) return nullptr;
        if (planned.reuse && last_block_[kind]) return last_block_[kind];
        uint8_t* at = copy(planned.data, planned.data_bytes);
        slot_used_ += planned.bytes - planned.data_bytes;
        last_block_[kind] = at;
        return at;
    }

    std::vector<uint8_t>& slot_;
    size_t slot_used_ = 0;
    KeyDeriver deriver_;
    std::vector<DrawKeys> keys_;
    StringKeyedCache cache_;
    UniformPlanner uniforms_;
    StateShadow shadow_;
    const void* last_block_[3] = {};
    bool memo_valid_ = false;
    VertexMode memo_mode_ = VertexMode::FixedFunction;
    VertexLayout memo_layout_;
    std::shared_ptr<const VertexProgramSnapshot> memo_snapshot_;
    FixedVertexKey memo_fixed_;
    VertexInputs memo_inputs_;
    uint64_t sink_ = 0, certified_ = 0;
};

// The emitter's order since K1 (draw_vita.cpp DrawEmitter::draw), with libgxm calls left out.
class CurrentPipeline {
public:
    explicit CurrentPipeline(std::vector<uint8_t>& slot) : slot_(slot) {}

    void run(const FrameList& frame, StepTimes& t) {
        slot_used_ = 0;
        uniforms_.restart_reuse();
        Clock::time_point at = Clock::now();
        const auto lap = [&](double& step) {
            const Clock::time_point now = Clock::now();
            step += std::chrono::duration<double, std::nano>(now - at).count();
            at = now;
        };
        deriver_.apply_uploads(frame);
        lap(t.keys);
        for (size_t i = 0; i < frame.draws().size(); ++i) {
            const DrawCall& call = frame.draws()[i];
            const GeometryPlan plan = plan_geometry(call);
            const bool indexed = call.indices.size != 0;
            uint32_t offending = 0;
            const bool within = !indexed || indices_within_limit(frame, call, &offending);
            lap(t.rest);

            size_t vertex_bytes = call.vertices.size;
            if (!indexed) vertex_bytes = std::min(vertex_bytes, (size_t(call.first) + call.count) * call.layout.stride);
            uint8_t* vertices = reserve(vertex_bytes);
            const uint8_t* run = frame.arena().data() + call.vertices.offset;
            if (call.vertex_data && call.vertex_data->lowering_pending() && call.layout.stride) {
                const bool bounded = VertexBoundsScan(call.layout).copy_bounded(vertices, run, vertex_bytes,
                                                                                call.vertices.size / call.layout.stride);
                call.vertex_data->resolve_lowering_proved(bounded);
            } else {
                copy_run(vertices, run, vertex_bytes);
            }
            lap(t.copies);

            const DrawKeyIds keys = deriver_.derive_ids(frame, call, false);
            lap(t.keys);
            const KeyId inputs = inputs_for(call, keys.vertex);
            PairKey pair;
            pair.keys = keys;
            pair.inputs = inputs;
            pair.blend = blend_bits(effective_blend(call.pipeline));
            if (!recent_valid_ || !(pair == recent_)) {
                recent_answer_ = pairs_.intern(pair, key_hash(pair));
                recent_ = pair;
                recent_valid_ = true;
            }
            lap(t.resolve);

            if (plan.source == IndexSource::ArenaIndices) {
                uint8_t* indices = reserve(plan.arena_index_bytes);
                copy_run(indices, frame.arena().data() + call.indices.offset + call.first * 2u, plan.arena_index_bytes);
            }
            lap(t.copies);

            const void* vertex_buffer = nullptr;
            if (call.program.vertex == VertexMode::Nv2a) vertex_buffer = block(uniforms_.nv2a_constants(*call.vertex_data), 0);
            else if (call.program.vertex == VertexMode::FixedFunction) vertex_buffer = block(uniforms_.fixed_block(call.vertex_uniforms), 1);
            const void* fragment_buffer = block(uniforms_.fragment_block(deriver_.table().fragment(keys.fragment), call), 2);
            float target[4] = {640, 480, 16777215.0f, 0};
            const bool default_reserve = uniforms_.default_needs_reserve(recent_answer_, DefaultValues::from_floats(target, 4),
                                                                         i == 0, DefaultStage::Vertex);
            lap(t.uniforms);

            BoundState wanted;
            wanted.vertex_program = keys.vertex;
            wanted.fragment_program = keys.fragment;
            wanted.stream_base[0] = uint64_t(reinterpret_cast<uintptr_t>(vertices));
            wanted.vertex_buffer[0] = uint64_t(reinterpret_cast<uintptr_t>(vertex_buffer));
            wanted.fragment_buffer[0] = uint64_t(reinterpret_cast<uintptr_t>(fragment_buffer));
            for (int stage = 0; stage < 4; ++stage) wanted.texture[stage] = call.textures[stage].texture;
            set_raster_fields(wanted, call, call.viewport, true);
            const Delta delta = shadow_.diff(wanted);
            if (!delta.empty()) shadow_.apply(delta);
            sink_ += uint64_t(within) + uint64_t(default_reserve) + plan.splits.size();
            lap(t.rest);
        }
        deriver_.apply_destroys(frame);
    }

    uint64_t sink() const { return sink_; }

private:
    // DrawEmitter::inputs_for's memo, reduced to the last entry and a map (the emitter keeps the last 16).
    KeyId inputs_for(const DrawCall& call, KeyId vertex_key) {
        const bool nv2a = call.program.vertex == VertexMode::Nv2a;
        const VertexProgramSnapshot* snapshot = nv2a ? call.vertex_data->shader_snapshot().get() : nullptr;
        if (memo_valid_ && memo_snapshot_ == snapshot && memo_vertex_ == (nv2a ? 0 : vertex_key) &&
            memo_layout_ == call.layout)
            return memo_inputs_;
        VertexInputs inputs;
        std::string reason;
        if (nv2a) nv2a_vertex_inputs(call.vertex_data->shader(), call.layout, inputs, reason);
        else fixed_vertex_inputs(deriver_.table().vertex(vertex_key).fixed, call.layout, inputs, reason);
        memo_valid_ = true;
        memo_snapshot_ = snapshot;
        memo_vertex_ = nv2a ? 0 : vertex_key;
        memo_layout_ = call.layout;
        memo_inputs_ = inputs_.intern(inputs, key_hash(inputs));
        return memo_inputs_;
    }

    uint8_t* reserve(size_t bytes) {
        slot_used_ = (slot_used_ + 63) / 64 * 64;
        uint8_t* at = slot_.data() + slot_used_;
        slot_used_ += bytes;
        return at;
    }

    const void* block(const Block& planned, int kind) {
        if (planned.bytes == 0) return nullptr;
        if (planned.reuse && last_block_[kind]) return last_block_[kind];
        uint8_t* at = reserve(planned.bytes);
        copy_run(at, planned.data, planned.data_bytes);
        last_block_[kind] = at;
        return at;
    }

    std::vector<uint8_t>& slot_;
    size_t slot_used_ = 0;
    KeyDeriver deriver_;
    IdMap<VertexInputs> inputs_;
    IdMap<PairKey> pairs_;
    bool recent_valid_ = false;
    PairKey recent_;
    KeyId recent_answer_ = 0;
    UniformPlanner uniforms_;
    StateShadow shadow_;
    const void* last_block_[3] = {};
    bool memo_valid_ = false;
    const VertexProgramSnapshot* memo_snapshot_ = nullptr;   // the frame holds the snapshot while it is drawn
    KeyId memo_vertex_ = 0;
    VertexLayout memo_layout_;
    KeyId memo_inputs_ = 0;
    uint64_t sink_ = 0;
};

void report(const char* name, const StepTimes& t, double frames) {
    const double per = frames * kDraws;
    const double total = t.lowering + t.keys + t.resolve + t.copies + t.uniforms + t.rest;
    std::printf("%-8s ns/draw: total %.0f = lowering %.0f + keys %.0f (certificate alone %.0f) + resolve %.0f + "
                "copies %.0f + uniforms %.0f + rest %.0f\n",
                name, total / per, t.lowering / per, t.keys / per, t.certificate / per, t.resolve / per,
                t.copies / per, t.uniforms / per, t.rest / per);
}

}  // namespace

int main() {
    const Scene scene = make_scene();
    std::vector<uint8_t> slot(16u << 20);
    // Each pipeline gets its own copy of every frame (the same random stream): a deferred draw's lowering is decided
    // once, so a frame cannot be drawn twice. The pipelines alternate frame by frame, so drift affects both alike.
    std::mt19937 legacy_random(1234), current_random(1234);
    LegacyPipeline legacy(slot);
    CurrentPipeline current(slot);
    StepTimes legacy_warm, legacy_timed, current_warm, current_timed;
    size_t run_bytes = 0;
    for (int f = 0; f < kWarmupFrames + kTimedFrames; ++f) {
        const FrameList legacy_frame = make_frame(scene, uint64_t(f), legacy_random);
        const FrameList current_frame = make_frame(scene, uint64_t(f), current_random);
        if (f == kWarmupFrames) {
            for (const DrawCall& draw : legacy_frame.draws()) run_bytes += draw.vertices.size + draw.indices.size;
        }
        const bool warm = f < kWarmupFrames;
        legacy.run(legacy_frame, warm ? legacy_warm : legacy_timed);
        current.run(current_frame, warm ? current_warm : current_timed);
        // The certificate on its own, for the current pipeline's report (it is inside derive_ids).
        if (!warm) {
            const Clock::time_point start = Clock::now();
            size_t certified = 0;
            for (const DrawCall& draw : current_frame.draws())
                if (detail::opaque_stage_material(draw)) certified += detail::opaque_stage_vertices(current_frame.arena(), draw);
            current_timed.certificate += std::chrono::duration<double, std::nano>(Clock::now() - start).count();
            run_bytes += certified * 0;
        }
    }
    std::printf("synthetic heavy frame: %d draws (%d NV2A, %d pre-transformed), %.2f MiB of vertex and index runs; "
                "%d timed frames\n",
                kDraws, kNv2aDraws, kPreTransformedDraws, double(run_bytes) / (1 << 20), kTimedFrames);
    report("legacy", legacy_timed, kTimedFrames);
    report("current", current_timed, kTimedFrames);
    std::printf("(checksums %llu %llu)\n", static_cast<unsigned long long>(legacy.sink()),
                static_cast<unsigned long long>(current.sink()));
    return 0;
}
