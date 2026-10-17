#pragma once
// The synthetic inputs and the baseline digests of the GLSL guard (spec M17-D9, plan Task 1).
//
// M17 adds Cg dialects to emitters that also write the GLES2 backend's GLSL ES, and that GLSL is production: its
// source is the identity of the Vita's persistent O3 shader seed. So before the first emitter change, every emitter
// is run on synthetic inputs covering each of its templates, and an FNV-1a 64 digest of the source it writes is
// pinned in kGlslDigests. A change to a shared emitter that moves a digest is a GLSL change; it either is a bug or
// must re-baseline the table on purpose (and the commit says so).
//
// Inputs are synthetic (hand-built programs, keys and draws). Nothing here comes from the game.
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <rhi/draw_types.h>
#include <xshader/glsl_vertex.h>

#include "gles2/combiner_source.h"
#include "gles2/stage_source.h"

namespace test_support {

// FNV-1a, 64 bits (offset basis 14695981039346656037, prime 1099511628211): the digest the spec names.
constexpr uint64_t fnv1a64(std::string_view text) {
    uint64_t hash = 14695981039346656037ull;
    for (const char c : text) {
        hash ^= uint8_t(c);
        hash *= 1099511628211ull;
    }
    return hash;
}

// One named emission: `source` is empty when the emitter refused the input (the test reports that as a failure).
struct GlslCase {
    std::string name;
    std::string source;
    std::string refusal;   // the emitter's reason when source is empty
};

namespace detail {

// ---- NV2A vertex programs (xshader::build_glsl_vertex) ----

inline xshader::Instruction vertex_instruction(xshader::MacOp mac, xshader::IluOp ilu, xshader::Output output) {
    using namespace xshader;
    Instruction ins;
    ins.mac = mac;
    ins.ilu = ilu;
    // Operands: A and C from inputs/constants as the NV2A allows (one input slot, one constant slot per instruction),
    // B from a constant. The slots are distinct from each other so that every declaration is used.
    ins.a.type = RegType::Input;
    ins.b.type = RegType::Constant;
    ins.c.type = RegType::Constant;
    ins.input_index = 3;
    ins.constant_index = 5;
    ins.output = output;
    ins.output_mask = 15;
    ins.final = true;
    return ins;
}

inline GlslCase vertex_case(const std::string& name, const xshader::Program& program,
                            const xshader::VertexGlslLimits& limits) {
    GlslCase out{name, {}, {}};
    xshader::VertexGlsl lowered;
    if (xshader::build_glsl_vertex(program, limits, lowered, out.refusal)) out.source = lowered.source;
    return out;
}

inline const char* const kMacNames[] = {"nop", "mov", "mul", "add", "mad", "dp3", "dph",
                                        "dp4", "dst", "min", "max", "slt", "sge", "arl"};
inline const char* const kIluNames[] = {"nop", "mov", "rcp", "rcc", "rsq", "exp", "log", "lit"};

inline void add_vertex_cases(std::vector<GlslCase>& cases) {
    using namespace xshader;
    VertexGlslLimits strict;
    VertexGlslLimits bounded;
    bounded.arithmetic = VertexArithmetic::Bounded;
    VertexGlslLimits relative;
    relative.relative_constants = true;
    relative.constants = 192;
    VertexGlslLimits bounded_relative = relative;
    bounded_relative.arithmetic = VertexArithmetic::Bounded;
    VertexGlslLimits auxiliary;
    auxiliary.auxiliary_outputs = true;
    VertexGlslLimits bounded_auxiliary = auxiliary;
    bounded_auxiliary.arithmetic = VertexArithmetic::Bounded;

    // Each MAC opcode alone, strict and bounded: the arithmetic templates (nv_mul, nv_add, the bounded nv_mulf, ...).
    for (int op = int(MacOp::Mov); op <= int(MacOp::Arl); ++op) {
        // ARL writes the address register, not an output register.
        const Output output = MacOp(op) == MacOp::Arl ? Output::None : Output::T0;
        const Program program{{vertex_instruction(MacOp(op), IluOp::Nop, output)}};
        const std::string name = std::string("vertex/mac_") + kMacNames[op];
        cases.push_back(vertex_case(name + "/strict", program, strict));
        cases.push_back(vertex_case(name + "/bounded", program, bounded));
    }
    // Each ILU opcode alone: RCP, RCC, RSQ, EXP, LOG and LIT bring their own helpers (nv_exp, nv_log, nv_lit).
    for (int op = int(IluOp::Mov); op <= int(IluOp::Lit); ++op) {
        auto ins = vertex_instruction(MacOp::Nop, IluOp(op), Output::T0);
        ins.output_from_ilu = true;
        const Program program{{ins}};
        const std::string name = std::string("vertex/ilu_") + kIluNames[op];
        cases.push_back(vertex_case(name + "/strict", program, strict));
        cases.push_back(vertex_case(name + "/bounded", program, bounded));
    }

    // A MAD whose constant is read through the address register (c[a0.x + n]): the relative template, which needs the
    // whole 192-slot array declared.
    auto relative_mad = vertex_instruction(MacOp::Mad, IluOp::Nop, Output::Pos);
    relative_mad.relative = true;
    const Program relative_program{{relative_mad}};
    cases.push_back(vertex_case("vertex/relative/strict", relative_program, relative));
    cases.push_back(vertex_case("vertex/relative/bounded", relative_program, bounded_relative));

    // EXP, LOG and LIT in one program next to a bounded MAD, so the helper set and its order are pinned together.
    std::vector<Instruction> special;
    special.push_back(vertex_instruction(MacOp::Mad, IluOp::Nop, Output::D0));
    special.back().final = false;
    for (const IluOp op : {IluOp::Exp, IluOp::Log, IluOp::Lit}) {
        auto ins = vertex_instruction(MacOp::Nop, op, Output::T1);
        ins.output_from_ilu = true;
        ins.final = false;
        special.push_back(ins);
    }
    special.push_back(vertex_instruction(MacOp::Mov, IluOp::Nop, Output::Pos));
    cases.push_back(vertex_case("vertex/exp_log_lit/strict", Program{special}, strict));
    cases.push_back(vertex_case("vertex/exp_log_lit/bounded", Program{special}, bounded));

    // The auxiliary outputs (oPts, oB0, oB1) the point draws add.
    std::vector<Instruction> points;
    for (const Output output : {Output::Pos, Output::D0, Output::D1, Output::Fog, Output::Pts, Output::B0, Output::B1,
                                Output::T0, Output::T1, Output::T2, Output::T3}) {
        points.push_back(vertex_instruction(MacOp::Mov, IluOp::Nop, output));
        points.back().final = false;
    }
    points.back().final = true;
    cases.push_back(vertex_case("vertex/auxiliary/strict", Program{points}, auxiliary));
    cases.push_back(vertex_case("vertex/auxiliary/bounded", Program{points}, bounded_auxiliary));
    // Auxiliary outputs requested for a program that writes none of them still change the signature.
    cases.push_back(vertex_case("vertex/auxiliary_unwritten/strict", relative_program,
                                [&] { auto l = relative; l.auxiliary_outputs = true; return l; }()));

    // Declared inputs narrowed to none: every input reads as zero.
    VertexGlslLimits no_inputs;
    no_inputs.declared_inputs = 0;
    cases.push_back(vertex_case("vertex/no_inputs/strict", Program{{vertex_instruction(MacOp::Mad, IluOp::Nop, Output::T0)}},
                                no_inputs));
}

// ---- Register combiners (gles2::build_combiner_source, GLSL ES dialect) ----

inline rhi::DrawCall combiner_draw() {
    rhi::DrawCall draw;
    draw.program.combiners = true;
    return draw;
}

// Stage 0: texture 0 (PROJECT2D) modulated by the diffuse colour into R0, the shape of the game's textured stages.
inline rhi::DrawCall textured_combiner(uint32_t mode0 = 1) {
    auto draw = combiner_draw();
    draw.program.combiner_textures = 1;
    draw.combiner.texture_modes[0] = mode0;
    draw.combiner.stage_count = 1;
    draw.combiner.rgb_inputs[0] = 0x08200000;
    draw.combiner.rgb_outputs[0] = 0x00000C00;
    return draw;
}

inline GlslCase combiner_case(const std::string& name, const rhi::DrawCall& draw, uint8_t lod_free = 0,
                              uint8_t unit_q = 0) {
    GlslCase out{name, {}, {}};
    auto key = rhi::gles2::make_combiner_key(draw);
    rhi::gles2::set_direct_reads(key, lod_free, unit_q);
    rhi::gles2::build_combiner_source(key, out.source, out.refusal, rhi::gles2::CombinerDialect::GlslEs);
    return out;
}

inline void add_combiner_cases(std::vector<GlslCase>& cases) {
    // A diffuse-only chain: no texture, no configuration uniforms.
    {
        auto draw = combiner_draw();
        draw.combiner.stage_count = 2;
        draw.combiner.rgb_inputs[0] = 0x04200000;
        draw.combiner.rgb_outputs[0] = 0x00000C00;
        cases.push_back(combiner_case("combiner/diffuse_only", draw));
    }
    // The direct-read bits, on and off, one at a time and together (M16-D2b).
    {
        const auto draw = textured_combiner();
        cases.push_back(combiner_case("combiner/textured/plain", draw));
        cases.push_back(combiner_case("combiner/textured/lod_free", draw, 1, 0));
        cases.push_back(combiner_case("combiner/textured/unit_q", draw, 0, 1));
        cases.push_back(combiner_case("combiner/textured/lod_free_unit_q", draw, 1, 1));
    }
    // Texture modes: PROJECT3D (2), passthrough (4) and BUMPENVMAP as stage 0.
    for (const uint32_t mode : {2u, 4u, 6u})
        cases.push_back(combiner_case("combiner/textured/mode" + std::to_string(mode), textured_combiner(mode), 1, 1));
    // Bump mapping: stage 1 is BUMPENVMAP over stage 0's texel, with and without the direct-read bits.
    {
        auto draw = textured_combiner();
        draw.program.combiner_textures = 3;
        draw.combiner.texture_modes[1] = 6;
        draw.combiner.bump[1][0] = 0.5f;
        cases.push_back(combiner_case("combiner/bump/plain", draw));
        cases.push_back(combiner_case("combiner/bump/lod_free", draw, 3, 0));
        cases.push_back(combiner_case("combiner/bump/unit_q", draw, 0, 3));
        cases.push_back(combiner_case("combiner/bump/lod_free_unit_q", draw, 3, 3));
    }
    // Every alpha comparison; Always writes no discard.
    for (int function = int(rhi::CompareFunc::Never); function <= int(rhi::CompareFunc::Always); ++function) {
        auto draw = textured_combiner();
        draw.program.alpha_test = rhi::CompareFunc(function);
        cases.push_back(combiner_case("combiner/alpha_compare/" + std::to_string(function), draw));
    }
    // The mux (selected C*D versus A*B) with each tie-break rule, and the dot-product modes.
    {
        auto draw = textured_combiner();
        draw.combiner.rgb_outputs[0] = 0x00004C00;
        draw.combiner.alpha_outputs[0] = 0x00004C00;
        cases.push_back(combiner_case("combiner/mux/lsb", draw));
        draw.combiner.flags = rhi::kCombinerMuxMsb;
        cases.push_back(combiner_case("combiner/mux/msb", draw));
        auto dot = textured_combiner();
        dot.combiner.rgb_outputs[0] = 0x00000C00 | (3u << 12);
        cases.push_back(combiner_case("combiner/dot_products", dot));
    }
    // Per-stage constants, the final combiner (with and without the specular add) and a full eight-stage chain.
    {
        auto draw = textured_combiner();
        draw.combiner.stage_count = 3;
        draw.combiner.flags = rhi::kCombinerUniqueC0 | rhi::kCombinerUniqueC1;
        for (uint32_t stage = 0; stage < 3; ++stage) {
            draw.combiner.rgb_inputs[stage] = 0x04010201;
            draw.combiner.alpha_inputs[stage] = 0x14110211;
            draw.combiner.rgb_outputs[stage] = 0x00000C00;
            draw.combiner.alpha_outputs[stage] = 0x00000C00;
        }
        cases.push_back(combiner_case("combiner/unique_constants", draw));
        draw.combiner.final_abcd = 0x04010200;
        draw.combiner.final_efg = 0x00001400;
        cases.push_back(combiner_case("combiner/final", draw));
        draw.combiner.flags |= rhi::kCombinerSpecular;
        cases.push_back(combiner_case("combiner/final_specular", draw));
        auto full = textured_combiner();
        full.combiner.stage_count = 8;
        for (uint32_t stage = 0; stage < 8; ++stage) {
            full.combiner.rgb_inputs[stage] = 0x04200000 + stage;
            full.combiner.rgb_outputs[stage] = 0x00000C00;
        }
        cases.push_back(combiner_case("combiner/eight_stages", full));
    }
}

// ---- Fixed-function pixel stages (gles2::build_stage_source) ----

inline GlslCase stage_case(const std::string& name, const rhi::ProgramKey& program, uint8_t lod_free = 0) {
    GlslCase out{name, {}, {}};
    auto key = rhi::gles2::make_stage_key(program);
    rhi::gles2::set_direct_reads(key, lod_free);
    rhi::gles2::build_stage_source(key, out.source, out.refusal);
    return out;
}

inline const char* const kStageOpNames[] = {"disable", "modulate", "select1", "select2", "blend_texture_alpha"};
inline const char* const kStageArgNames[] = {"texture", "current", "diffuse"};

inline void add_stage_cases(std::vector<GlslCase>& cases) {
    using rhi::StageArg;
    using rhi::StageOp;
    // Every colour and alpha operation of stage 0, over the arguments each one reads.
    for (int color = int(StageOp::Modulate); color <= int(StageOp::BlendTextureAlpha); ++color) {
        for (int alpha = int(StageOp::Modulate); alpha <= int(StageOp::BlendTextureAlpha); ++alpha) {
            rhi::ProgramKey program;
            program.stages[0] = {StageOp(color), StageArg::Texture, StageArg::Diffuse,
                                 StageOp(alpha), StageArg::Texture, StageArg::Diffuse};
            cases.push_back(stage_case(std::string("stage/ops/") + kStageOpNames[color] + "_" + kStageOpNames[alpha],
                                       program));
        }
    }
    for (int arg1 = int(StageArg::Texture); arg1 <= int(StageArg::Diffuse); ++arg1) {
        for (int arg2 = int(StageArg::Texture); arg2 <= int(StageArg::Diffuse); ++arg2) {
            rhi::ProgramKey program;
            program.stages[0] = {StageOp::Modulate, StageArg(arg1), StageArg(arg2),
                                 StageOp::Modulate, StageArg(arg2), StageArg(arg1)};
            cases.push_back(stage_case(std::string("stage/args/") + kStageArgNames[arg1] + "_" + kStageArgNames[arg2],
                                       program));
        }
    }
    // The logos' two textured stages, with the LOD-bias argument kept and dropped per stage (M16-D2b).
    rhi::ProgramKey two;
    two.stages[0] = {StageOp::Modulate, StageArg::Texture, StageArg::Diffuse,
                     StageOp::Modulate, StageArg::Texture, StageArg::Diffuse};
    two.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current,
                     StageOp::Modulate, StageArg::Texture, StageArg::Current};
    for (uint8_t lod_free = 0; lod_free < 4; ++lod_free)
        cases.push_back(stage_case("stage/two_textured/lod_free" + std::to_string(lod_free), two, lod_free));
    // Every alpha comparison on a textured stage.
    for (int function = int(rhi::CompareFunc::Never); function <= int(rhi::CompareFunc::Always); ++function) {
        auto program = two;
        program.alpha_test = rhi::CompareFunc(function);
        cases.push_back(stage_case("stage/alpha_compare/" + std::to_string(function), program));
    }
}

// ---- The fixed GLSL programs: libs/rhi/src/gles2/shaders/*.glsl ----

// The files embed_glsl.cmake turns into the generated header the backend compiles (libs/rhi/cmake/embed_glsl.cmake).
// The test reads the same files; CR is dropped so a checkout with CRLF digests like the repository's LF text.
inline const char* const kFixedProgramFiles[] = {"common.glsl",      "alpha_test.glsl",   "fixed.vert.glsl",
                                                 "stages.frag.glsl", "combiners.frag.glsl", "present.vert.glsl",
                                                 "present.frag.glsl"};

inline GlslCase fixed_program_case(const std::string& shader_dir, const std::string& file) {
    GlslCase out{"fixed/" + file, {}, {}};
    std::ifstream stream(shader_dir + "/" + file, std::ios::binary);
    if (!stream) {
        out.refusal = "cannot open " + shader_dir + "/" + file;
        return out;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    for (const char c : buffer.str())
        if (c != '\r') out.source.push_back(c);
    return out;
}

}  // namespace detail

// Every case, in a fixed order. `shader_dir` is libs/rhi/src/gles2/shaders.
inline std::vector<GlslCase> glsl_digest_cases(const std::string& shader_dir) {
    std::vector<GlslCase> cases;
    detail::add_vertex_cases(cases);
    detail::add_combiner_cases(cases);
    detail::add_stage_cases(cases);
    for (const char* file : detail::kFixedProgramFiles) cases.push_back(detail::fixed_program_case(shader_dir, file));
    return cases;
}

// name -> FNV-1a 64 of the GLSL the tree wrote when this table was baselined (plan Task 1 step 3). Every later
// emitter task keeps it green; a change meant to alter GLSL re-baselines it on purpose.
inline const std::map<std::string, uint64_t> kGlslDigests = {
    {"vertex/mac_mov/strict", 0xde447b5ea75e48e8ull},
    {"vertex/mac_mov/bounded", 0x9f7f4fc191bed265ull},
    {"vertex/mac_mul/strict", 0xc4e6832c406824d6ull},
    {"vertex/mac_mul/bounded", 0x7724b317a5c789d5ull},
    {"vertex/mac_add/strict", 0x50fc0c9c740485d3ull},
    {"vertex/mac_add/bounded", 0x2bd202f77de43bacull},
    {"vertex/mac_mad/strict", 0x5a91a7db7bfb4e5eull},
    {"vertex/mac_mad/bounded", 0x052628f4ed318379ull},
    {"vertex/mac_dp3/strict", 0xe3fb6005be8f5856ull},
    {"vertex/mac_dp3/bounded", 0xffb73161ea852335ull},
    {"vertex/mac_dph/strict", 0xb54602fe9ad5b3d3ull},
    {"vertex/mac_dph/bounded", 0xde64f8b6c4a7f7c8ull},
    {"vertex/mac_dp4/strict", 0xad6641787823f83cull},
    {"vertex/mac_dp4/bounded", 0x89b41cafb88f965dull},
    {"vertex/mac_dst/strict", 0x966d078d88a2daf3ull},
    {"vertex/mac_dst/bounded", 0xf80a4be2d8b2ec4eull},
    {"vertex/mac_min/strict", 0xd6198eec4d91be8aull},
    {"vertex/mac_min/bounded", 0x6a2653ccc5666c7dull},
    {"vertex/mac_max/strict", 0xfe7e377eb45a6f5eull},
    {"vertex/mac_max/bounded", 0x8cccd2a83704b239ull},
    {"vertex/mac_slt/strict", 0xf3b998757d70236eull},
    {"vertex/mac_slt/bounded", 0xcdace13771137e09ull},
    {"vertex/mac_sge/strict", 0xf4ffe85d1df45976ull},
    {"vertex/mac_sge/bounded", 0x5bb9c16ff0d24e5dull},
    {"vertex/mac_arl/strict", 0x8ebf6fdc1f27c664ull},
    {"vertex/mac_arl/bounded", 0xb352a6ac91a7b511ull},
    {"vertex/ilu_mov/strict", 0xed03f7ce1479ff1bull},
    {"vertex/ilu_mov/bounded", 0xbd3a8724a238bca4ull},
    {"vertex/ilu_rcp/strict", 0x3f0fe741e0c3203full},
    {"vertex/ilu_rcp/bounded", 0xd2d124a003fc70ccull},
    {"vertex/ilu_rcc/strict", 0x3174a5a7a816de54ull},
    {"vertex/ilu_rcc/bounded", 0x7178284c21da6803ull},
    {"vertex/ilu_rsq/strict", 0x27dc7f6a873f29a2ull},
    {"vertex/ilu_rsq/bounded", 0x9939608565bcabe1ull},
    {"vertex/ilu_exp/strict", 0x121f7761d4856af7ull},
    {"vertex/ilu_exp/bounded", 0xd6a05cee8814567aull},
    {"vertex/ilu_log/strict", 0xa252b5272db04e09ull},
    {"vertex/ilu_log/bounded", 0xc84ce8c25eb240c4ull},
    {"vertex/ilu_lit/strict", 0x2cbd1f42481fb2c4ull},
    {"vertex/ilu_lit/bounded", 0xa57d4d1473b407c9ull},
    {"vertex/relative/strict", 0x325e86c8323e38d5ull},
    {"vertex/relative/bounded", 0x83113bbe96b376bdull},
    {"vertex/exp_log_lit/strict", 0x2371d7eaac99423full},
    {"vertex/exp_log_lit/bounded", 0xa89bc6bd0dd3001cull},
    {"vertex/auxiliary/strict", 0x0557e5d67a1b812aull},
    {"vertex/auxiliary/bounded", 0x77bfe70979c0ab6bull},
    {"vertex/auxiliary_unwritten/strict", 0x581772d5b9a9dbccull},
    {"vertex/no_inputs/strict", 0x18e6c8bcd448fe18ull},
    {"combiner/diffuse_only", 0xca417fb3614ed4bbull},
    {"combiner/textured/plain", 0xdaef93a4914de542ull},
    {"combiner/textured/lod_free", 0xcf741012e5cbd1f1ull},
    {"combiner/textured/unit_q", 0x3734e565161d0a6aull},
    {"combiner/textured/lod_free_unit_q", 0x88e18bd3b28a6849ull},
    {"combiner/textured/mode2", 0x88e18bd3b28a6849ull},
    {"combiner/textured/mode4", 0xfe21c4546e01e00bull},
    {"combiner/textured/mode6", 0xf38bfa2361ab6dd2ull},
    {"combiner/bump/plain", 0x8f9ee428458adc41ull},
    {"combiner/bump/lod_free", 0x73ce5d31e088023aull},
    {"combiner/bump/unit_q", 0xff9456741108b49bull},
    {"combiner/bump/lod_free_unit_q", 0x11c4c8705c121a64ull},
    {"combiner/alpha_compare/0", 0x2b0d3aeb80e49cd5ull},
    {"combiner/alpha_compare/1", 0x3407553841b36f81ull},
    {"combiner/alpha_compare/2", 0x98083af10d21b9fdull},
    {"combiner/alpha_compare/3", 0x9710b0ec8c059164ull},
    {"combiner/alpha_compare/4", 0x838b4ea895c9b3bbull},
    {"combiner/alpha_compare/5", 0x1a38cc07c2a6f949ull},
    {"combiner/alpha_compare/6", 0x24d4c4cb650a837aull},
    {"combiner/alpha_compare/7", 0xdaef93a4914de542ull},
    {"combiner/mux/lsb", 0x8cb976c35e92f17full},
    {"combiner/mux/msb", 0xaef3cf84d2de2264ull},
    {"combiner/dot_products", 0xf90a907f946b2866ull},
    {"combiner/unique_constants", 0xb23775ad92c54c72ull},
    {"combiner/final", 0x90679e5b49add964ull},
    {"combiner/final_specular", 0x90679e5b49add964ull},
    {"combiner/eight_stages", 0xc08c410b534298e9ull},
    {"stage/ops/modulate_modulate", 0x418c7374ed4ddcc8ull},
    {"stage/ops/modulate_select1", 0x7dbc9a4777c29580ull},
    {"stage/ops/modulate_select2", 0xfc3ad4acf9d2aad3ull},
    {"stage/ops/modulate_blend_texture_alpha", 0x312ac269718d7c19ull},
    {"stage/ops/select1_modulate", 0x1215e437d6189eeaull},
    {"stage/ops/select1_select1", 0x9dcadffff4bf966eull},
    {"stage/ops/select1_select2", 0xe1bdcda6adec2085ull},
    {"stage/ops/select1_blend_texture_alpha", 0xbca91afecc485eb3ull},
    {"stage/ops/select2_modulate", 0x08d98e3c934593a3ull},
    {"stage/ops/select2_select1", 0x8f4763638df0699dull},
    {"stage/ops/select2_select2", 0xf8143defe8cad7c7ull},
    {"stage/ops/select2_blend_texture_alpha", 0xb5f68615f103033aull},
    {"stage/ops/blend_texture_alpha_modulate", 0x32574f15523cdfb7ull},
    {"stage/ops/blend_texture_alpha_select1", 0xdaaf944021875529ull},
    {"stage/ops/blend_texture_alpha_select2", 0xdad2657f56f8e5b2ull},
    {"stage/ops/blend_texture_alpha_blend_texture_alpha", 0xd9bb45fe11cb49deull},
    {"stage/args/texture_texture", 0x3fff3fcc7375d5a6ull},
    {"stage/args/texture_current", 0xeb4c4080a6b8dfe4ull},
    {"stage/args/texture_diffuse", 0x099e505dff409a82ull},
    {"stage/args/current_texture", 0xca755a92d344061cull},
    {"stage/args/current_current", 0xc88ca9feeb17a517ull},
    {"stage/args/current_diffuse", 0x068656a289d139f9ull},
    {"stage/args/diffuse_texture", 0x81192525365b1612ull},
    {"stage/args/diffuse_current", 0x0f04888f0b33daedull},
    {"stage/args/diffuse_diffuse", 0xe03bdad99f38d95full},
    {"stage/two_textured/lod_free0", 0x79d34629a2b42009ull},
    {"stage/two_textured/lod_free1", 0x543a58f7d9f85a8eull},
    {"stage/two_textured/lod_free2", 0x63e76b56dd28de09ull},
    {"stage/two_textured/lod_free3", 0xae0155d4526b3cfcull},
    {"stage/alpha_compare/0", 0x6c3b382dc12a2b67ull},
    {"stage/alpha_compare/1", 0xab4700576be494aeull},
    {"stage/alpha_compare/2", 0xc74b77f78012d60cull},
    {"stage/alpha_compare/3", 0xa619b4f4f77374e5ull},
    {"stage/alpha_compare/4", 0x3106a688d55260f0ull},
    {"stage/alpha_compare/5", 0xb9dfd4008b78da18ull},
    {"stage/alpha_compare/6", 0xec3ae822235d278bull},
    {"stage/alpha_compare/7", 0x79d34629a2b42009ull},
    {"fixed/common.glsl", 0x4052c3230c9d2efeull},
    {"fixed/alpha_test.glsl", 0x58eaccf7067b9ac7ull},
    {"fixed/fixed.vert.glsl", 0x6ff60350ceb082dfull},
    {"fixed/stages.frag.glsl", 0x377e0b0fe48c9680ull},
    {"fixed/combiners.frag.glsl", 0x921a88d95553a45cull},
    {"fixed/present.vert.glsl", 0x7913f2dd8f40c8f4ull},
    {"fixed/present.frag.glsl", 0x827acda3536b5624ull},
};

}  // namespace test_support
