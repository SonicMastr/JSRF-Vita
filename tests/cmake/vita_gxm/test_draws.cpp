// Shim tests of plan Task 30 (draws on the device): the patched-program cache (spec M17-D10, D11) and, below it, the
// draw emitter (M17-D4 to D6, D9a). They drive libs/rhi/src/gxm/m17/vita/program_cache_vita.cpp and draw_vita.cpp
// against the libgxm recording shim.
#include <algorithm>
#include <cstring>
#include <limits>

#include "../../xshader/microcode_builder.h"
#include "draw_fixture.h"
#include "gxm/m17/fixed_vertex_cg.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/vita/program_cache_vita.h"
#include "gxm_shim.h"
#include "gxm_test.h"

using namespace rhi;
using namespace rhi::gxm::m17;
using namespace rhi::gxm::m17::vita;
using namespace t30;

namespace {

// One recorded fixed-function draw with the keys and inputs the renderer would derive for it.
struct KeyedDraw {
    FrameList frame;
    DrawCall draw;
    DrawKeys keys;
    VertexInputs inputs;
};

KeyedDraw keyed_fixed_draw(AttribType colour_type = AttribType::UByte4Norm) {
    KeyedDraw d;
    d.frame.begin_frame(1);
    d.frame.begin_pass(Target::Backbuffer, ClearOp{});
    d.draw = fixed_draw(d.frame);
    d.draw.layout.attributes[1].type = colour_type;
    d.frame.draw(d.draw);
    d.frame.end_pass();
    d.frame.present();
    KeyDeriver deriver;
    d.keys = deriver.derive(d.frame, d.draw, false);
    std::string reason;
    require(fixed_vertex_inputs(d.keys.vertex.fixed, d.draw.layout, d.inputs, reason), reason);
    return d;
}

SceGxmBlendInfo blend_info_of(const GxmCall& create_fragment) {
    const GxmBlob* blob = shim_blob(create_fragment, 4);
    require(blob != nullptr && blob->bytes.size() == sizeof(SceGxmBlendInfo), "the call recorded a blend info");
    SceGxmBlendInfo info;
    std::memcpy(&info, blob->bytes.data(), sizeof info);
    return info;
}

}  // namespace

// ---- the program cache ---------------------------------------------------------------------------------------------------

GXM_TEST("a bank program is checked, then registered, once, and patched once per layout") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add(d.keys, d.inputs);
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);

    const size_t start = shim_calls().size();
    DrawPrograms programs;
    const rhi::gxm::BlendKey blend = effective_blend(PipelineState{});
    require(cache.resolve(d.keys, d.inputs, blend, programs, err), err);
    require(programs.vertex && programs.fragment, "both programs came back");
    require(programs.resolution == Resolution::Exact && !programs.magenta, "an exact match");
    require(programs.vertex->id != 0 && programs.fragment->id != 0, "ids are never 0 (the shadow's kUnused)");
    require(count_calls("sceGxmProgramCheck", start) == 2, "the vertex and the fragment GXP are each checked");
    require(count_calls("sceGxmShaderPatcherRegisterProgram", start) == 2, "and each registered");
    // Check before register, for each program.
    const size_t check = shim_find("sceGxmProgramCheck", start);
    const size_t reg = shim_find("sceGxmShaderPatcherRegisterProgram", start);
    require(check < reg, "sceGxmProgramCheck comes before sceGxmShaderPatcherRegisterProgram");
    require(count_calls("sceGxmShaderPatcherCreateVertexProgram", start) == 1, "one vertex program patched");
    require(count_calls("sceGxmShaderPatcherCreateFragmentProgram", start) == 1, "one fragment program patched");

    // The same draw again: answered from the cache, no libgxm call at all.
    const size_t before = shim_calls().size();
    DrawPrograms again;
    require(cache.resolve(d.keys, d.inputs, blend, again, err), err);
    require(shim_calls().size() == before, "a cached draw makes no libgxm call");
    require(again.vertex == programs.vertex && again.fragment == programs.fragment, "the same patched programs");

    // Another blend: the fragment GXP is registered already, so only a new fragment program is patched.
    PipelineState alpha;
    alpha.blend_enable = true;
    alpha.src = BlendFactor::SrcAlpha;
    alpha.dst = BlendFactor::OneMinusSrcAlpha;
    DrawPrograms blended;
    const size_t mid = shim_calls().size();
    require(cache.resolve(d.keys, d.inputs, effective_blend(alpha), blended, err), err);
    require(count_calls("sceGxmProgramCheck", mid) == 0 && count_calls("sceGxmShaderPatcherRegisterProgram", mid) == 0,
            "a registered program is not registered again");
    require(count_calls("sceGxmShaderPatcherCreateFragmentProgram", mid) == 1, "a new blend patches a new fragment program");
    require(count_calls("sceGxmShaderPatcherCreateVertexProgram", mid) == 0, "the vertex program is reused");
    require(blended.vertex == programs.vertex && blended.fragment != programs.fragment, "same vertex, new fragment");
    require(f.stats.vertex_programs_patched == 1 + 2 && f.stats.fragment_programs_patched == 1 + 1 + 2,
            "the statistics count the draw pairs and the two synthetic pairs");
    require_clean();
}

GXM_TEST("the vertex attributes take their registers from the compiled program, in the program's own order") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add(d.keys, d.inputs);
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);
    const size_t start = shim_calls().size();
    DrawPrograms programs;
    require(cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), err);

    const std::vector<GxmCall> creates = calls_named("sceGxmShaderPatcherCreateVertexProgram", start);
    require(creates.size() == 1, "one vertex program");
    const std::vector<SceGxmVertexAttribute> attributes = attributes_of(creates[0]);
    require(attributes.size() == d.inputs.inputs.size(), "one attribute per bound input");
    // The fixture's program reflects its attributes at registers 0, 4, 8, ... in ascending slot order.
    for (size_t i = 0; i < attributes.size(); ++i) {
        const VertexInput& input = d.inputs.inputs[i];
        require(attributes[i].regIndex == 4 * i, "register " + std::to_string(i) + " comes from reflection");
        require(attributes[i].streamIndex == input.stream && attributes[i].offset == input.offset,
                "stream and offset follow the input");
        require(attributes[i].componentCount == input.components, "component count follows the layout");
        require(attributes[i].format == (input.format == InputFormat::U8N ? SCE_GXM_ATTRIBUTE_FORMAT_U8N
                                                                          : SCE_GXM_ATTRIBUTE_FORMAT_F32), "format");
    }
    const std::vector<SceGxmVertexStream> streams = streams_of(creates[0]);
    require(streams.size() == d.inputs.stream_count(), "the declared streams");
    require(streams[0].stride == 24 && streams[0].indexSource == SCE_GXM_INDEX_SOURCE_INDEX_16BIT, "stream 0 is the draw's");
    require(streams.size() == 2 && streams[1].stride == 0, "stream 1 is the constant block (stride 0)");
    require(programs.vertex->stream_count == 2, "the patched program knows it reads two streams");
    require_clean();
}

GXM_TEST("an attribute the compiler stripped is not bound") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add(d.keys, d.inputs);
    // The program keeps position and uv0 only, so the others have no reflected parameter.
    VertexInputs kept = d.inputs;
    kept.inputs.erase(std::remove_if(kept.inputs.begin(), kept.inputs.end(), [](const VertexInput& input) {
        return input.id != uint8_t(AttribSlot::Position) && input.id != uint8_t(AttribSlot::Tex0);
    }), kept.inputs.end());
    TestBank thin;
    thin.add_vertex(d.keys.vertex, kept);
    thin.add_fragment(d.keys.fragment);
    f.load_bank(thin);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);
    const size_t start = shim_calls().size();
    DrawPrograms programs;
    require(cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), err);
    const std::vector<SceGxmVertexAttribute> attributes =
        attributes_of(calls_named("sceGxmShaderPatcherCreateVertexProgram", start)[0]);
    require(attributes.size() == 2, "only the reflected attributes are bound");
    require_clean();
}

GXM_TEST("a missing fragment program draws magenta on the draw's own vertex program, and the miss is logged") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add_vertex(d.keys.vertex, d.inputs);   // no fragment program
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);
    DrawPrograms programs;
    require(cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), err);
    require(programs.resolution == Resolution::Magenta && programs.magenta, "magenta");
    require(programs.vertex && programs.fragment, "magenta still has both programs");
    require(f.stats.bank_misses == 1 && f.stats.magenta_draws == 1, "counted once");
    require(f.misses.pending().size() == 1 && contains(f.misses.pending()[0], "fragment "), "the key is in the miss log");
    // Resolved again from the cache, counted again: the statistics count draws.
    require(cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), err);
    require(f.stats.bank_misses == 2 && f.stats.magenta_draws == 2, "every magenta draw is counted");
    require(f.misses.pending().size() == 1, "but the key is logged once");
    require_clean();
}

GXM_TEST("a missing vertex program fails the draw naming the key, and a strict run fails on any miss") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    std::string err;
    DrawPrograms programs;
    {
        TestBank bank;
        bank.add_fragment(d.keys.fragment);   // no vertex program
        f.load_bank(bank);
        ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
        require(cache.initialize(err), err);
        require(!cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), "no vertex program");
        require(contains(err, "vertex ") && contains(err, "bank"), "the error names the missing vertex key: " + err);
        require(f.stats.bank_misses == 1, "counted");
    }

    // Strict: a missing fragment program is fatal as well.
    shim_reset();
    Fixture g;
    g.open();
    TestBank only_vertex;
    only_vertex.add_vertex(d.keys.vertex, d.inputs);
    g.load_bank(only_vertex);
    ProgramCacheConfig strict;
    strict.fail_on_miss = true;
    ProgramCache strict_cache(g.device, *g.bank, g.keys, strict, g.stats, g.misses);
    require(strict_cache.initialize(err), err);
    require(!strict_cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), "strict miss");
    require(contains(err, "fragment "), "the error names the fragment key: " + err);
    require(g.misses.pending().size() == 1, "the miss is still logged for the next bank build");
    require_clean();
}

GXM_TEST("a bounded vertex program missing from the bank falls back to the strict program") {
    shim_reset();
    Fixture f;
    f.open();
    // mov oPos, v0 ; mov oD0, v3 (END): the same program as the strict key below, lowered both ways.
    auto mov = [](uint32_t input, uint32_t out, bool last) {
        xshader_test::Fields fields;
        fields.mac = xshader_test::kMacMov;
        fields.a_mux = xshader_test::kMuxInput;
        fields.input = input;
        fields.out_mask = 15;
        fields.out_address = xshader_test::output_address(out);
        fields.final = last ? 1 : 0;
        return xshader_test::encode(fields);
    };
    const std::vector<uint32_t> words = xshader_test::program({mov(0, 0, false), mov(3, 3, true)});
    xshader::VertexGlslLimits limits;
    limits.declared_inputs = 0x0009;
    std::string reason;
    auto snapshot = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    require(bool(snapshot), reason);

    DrawKeys keys = [&] {
        KeyedDraw fixed = keyed_fixed_draw();
        return fixed.keys;   // a stage fragment key for the pair; the vertex key is replaced below
    }();
    keys.vertex = VertexProgramKey{};
    keys.vertex.family = Family::Nv2aVertex;
    keys.vertex.xvs = snapshot->microcode();
    keys.vertex.lowering = Lowering::Bounded;
    keys.strict_fallback = keys.vertex;
    keys.strict_fallback->lowering = Lowering::Strict;

    VertexLayout layout;
    layout.stride = 32;
    layout.count = 2;
    layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
    VertexInputs inputs;
    require(nv2a_vertex_inputs(*snapshot, layout, inputs, reason), reason);

    TestBank bank;
    bank.add_vertex(*keys.strict_fallback, inputs);   // only the strict program
    bank.add_fragment(keys.fragment);
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);
    DrawPrograms programs;
    require(cache.resolve(keys, inputs, effective_blend(PipelineState{}), programs, err), err);
    require(programs.resolution == Resolution::StrictFallback, "strict fallback");
    require(f.stats.strict_fallbacks == 1 && f.stats.bank_misses == 1, "counted");
    // The NV2A program's default uniforms are looked up by name.
    require(programs.vertex->nv_target && programs.vertex->nv_texture_scale01 && programs.vertex->nv_texture_scale23 &&
            programs.vertex->nv_special, "the four default uniforms are found");
    require_clean();
}

GXM_TEST("no repeated create after a failed create") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add(d.keys, d.inputs);
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);

    shim_fail("sceGxmShaderPatcherCreateVertexProgram", kShimErrorOutOfVertexUsseMemory);
    const size_t start = shim_calls().size();
    DrawPrograms programs;
    require(!cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), "the create fails");
    require(contains(err, "vertex USSE") && contains(err, "0x805B0023"), "the error names the pool and the code: " + err);
    require(count_calls("sceGxmShaderPatcherCreateVertexProgram", start) == 1, "one attempt");
    require(f.stats.patcher_failures == 1, "counted");

    // The failure injection is spent, so a retry would succeed: the memo must answer instead.
    std::string again;
    require(!cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, again), "still failed");
    require(again == err, "the same error");
    require(count_calls("sceGxmShaderPatcherCreateVertexProgram", start) == 1, "no second create");
    require(f.stats.patcher_failures == 1, "the memo does not count again");
    require_clean();
}

GXM_TEST("a fragment patch failure names the fragment pool") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    std::string err;
    DrawPrograms programs;
    {
        TestBank bank;
        bank.add(d.keys, d.inputs);
        f.load_bank(bank);
        ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
        require(cache.initialize(err), err);
        shim_fail("sceGxmShaderPatcherCreateFragmentProgram", kShimErrorOutOfFragmentUsseMemory);
        require(!cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), "the create fails");
        require(contains(err, "fragment USSE") && contains(err, "0x805B0024"), "the error names the pool: " + err);
    }

    // A registration that runs out of patcher buffer memory names that pool.
    shim_reset();
    Fixture g;
    g.open();
    TestBank other;
    other.add(d.keys, d.inputs);
    g.load_bank(other);
    ProgramCache buffer_cache(g.device, *g.bank, g.keys, {}, g.stats, g.misses);
    require(buffer_cache.initialize(err), err);
    shim_fail("sceGxmShaderPatcherRegisterProgram", kShimErrorOutOfBufferMemory);
    require(!buffer_cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), "register fails");
    require(contains(err, "buffer"), "the error names the patcher buffer: " + err);
    require_clean();
}

GXM_TEST("the caches are bounded, and a full cache fails the draw and logs once") {
    shim_reset();
    Fixture f;
    f.open();
    KeyedDraw d = keyed_fixed_draw();
    KeyedDraw other = keyed_fixed_draw();
    other.draw.layout.attributes[2].offset = 12;   // another layout: another patched vertex program, same bank program
    other.draw.layout.attributes[1].offset = 20;
    other.draw.layout.attributes[1].type = AttribType::Float1;
    VertexInputs other_inputs;
    std::string err;
    require(fixed_vertex_inputs(d.keys.vertex.fixed, other.draw.layout, other_inputs, err), err);
    require(other_inputs != d.inputs, "the second layout binds differently");
    TestBank bank;
    bank.add(d.keys, d.inputs);
    f.load_bank(bank);
    ProgramCacheConfig tiny;
    tiny.max_vertex_programs = 1;
    ProgramCache cache(f.device, *f.bank, f.keys, tiny, f.stats, f.misses, [&](const std::string& line) { f.log_lines.push_back(line); });
    require(cache.initialize(err), err);
    DrawPrograms programs;
    require(cache.resolve(d.keys, d.inputs, effective_blend(PipelineState{}), programs, err), err);
    require(!cache.resolve(d.keys, other_inputs, effective_blend(PipelineState{}), programs, err), "the cache is full");
    require(contains(err, "vertex") && contains(err, "full") && contains(err, "1"), "the error names the cache: " + err);
    std::string again;
    require(!cache.resolve(d.keys, other_inputs, effective_blend(PipelineState{}), programs, again), "still full");
    size_t logged = 0;
    for (const std::string& line : f.log_lines) logged += contains(line, "full");
    require(logged == 1, "logged once");
    require(cache.vertex_program_count() == 1, "the cache did not grow");
    require_clean();
}

GXM_TEST("the blend key reaches the patcher with GXM's mask order and the zero-mask trap kept out") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add(d.keys, d.inputs);
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(cache.initialize(err), err);

    PipelineState alpha;
    alpha.blend_enable = true;
    alpha.src = BlendFactor::SrcAlpha;
    alpha.dst = BlendFactor::OneMinusSrcAlpha;
    alpha.color_write_mask = 0x7;   // RHI: R, G, B; GXM orders A, R, G, B
    PipelineState zero_mask;
    zero_mask.color_write_mask = 0;
    const size_t start = shim_calls().size();
    DrawPrograms programs;
    require(cache.resolve(d.keys, d.inputs, effective_blend(alpha), programs, err), err);
    require(cache.resolve(d.keys, d.inputs, effective_blend(zero_mask), programs, err), err);
    const std::vector<GxmCall> fragments = calls_named("sceGxmShaderPatcherCreateFragmentProgram", start);
    require(fragments.size() == 2, "two blends, two fragment programs");

    const SceGxmBlendInfo blended = blend_info_of(fragments[0]);
    require(blended.colorMask == (SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B), "mask order");
    require(blended.colorFunc == SCE_GXM_BLEND_FUNC_ADD && blended.alphaFunc == SCE_GXM_BLEND_FUNC_ADD, "add");
    require(blended.colorSrc == SCE_GXM_BLEND_FACTOR_SRC_ALPHA && blended.colorDst == SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            "colour factors");

    // A zero colour mask would disable the fragment program (SDK graphics guide 4.6), losing its discard: the program is
    // patched with ZERO/ONE ADD over all four channels instead (spec M17-D4).
    const SceGxmBlendInfo kept = blend_info_of(fragments[1]);
    require(kept.colorMask == SCE_GXM_COLOR_MASK_ALL, "all channels are written");
    require(kept.colorFunc == SCE_GXM_BLEND_FUNC_ADD && kept.colorSrc == SCE_GXM_BLEND_FACTOR_ZERO &&
            kept.colorDst == SCE_GXM_BLEND_FACTOR_ONE, "ZERO/ONE ADD leaves the target unchanged");

    // The draw's fragment output is the RGBA8 target (UCHAR4), without multisampling, and no vertex program.
    require(fragments[0].args[2] == SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4 && fragments[0].args[3] == SCE_GXM_MULTISAMPLE_NONE,
            "UCHAR4 output, no multisample");
    require(fragments[0].args[5] == 0, "no vertex program is linked: the interpolants are contiguous (spec M17-D9)");
    require_clean();
}

GXM_TEST("the synthetic present and clear pairs are patched without a blend and exposed") {
    shim_reset();
    Fixture f;
    f.open();
    TestBank bank;
    f.load_bank(bank);
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    const size_t start = shim_calls().size();
    require(cache.initialize(err), err);
    for (const SyntheticPrograms* pair : {&cache.present(), &cache.clear()}) {
        require(pair->vertex && pair->vertex->program && pair->fragment && pair->fragment->program, "both patched");
        require(pair->vertex->id != 0 && pair->fragment->id != 0, "ids");
    }
    require(cache.present().vertex->id != cache.clear().vertex->id &&
            cache.present().fragment->id != cache.clear().fragment->id, "distinct programs");
    const std::vector<GxmCall> fragments = calls_named("sceGxmShaderPatcherCreateFragmentProgram", start);
    require(fragments.size() == 2, "present and clear fragment programs");
    for (const GxmCall& call : fragments) require(call.args[4] == 0, "no blend");
    // The two vertex programs are patched with the layouts the vertex_inputs.h constants name.
    const std::vector<GxmCall> vertices = calls_named("sceGxmShaderPatcherCreateVertexProgram", start);
    require(vertices.size() == 2, "present and clear vertex programs");
    const std::vector<SceGxmVertexAttribute> present = attributes_of(vertices[0]);
    require(present.size() == 2 && present[1].componentCount == 2 && present[1].offset == 16, "present: position, uv");
    require(streams_of(vertices[0]).size() == 1 && streams_of(vertices[0])[0].stride == kPresentVertexStride, "one stream");
    const std::vector<SceGxmVertexAttribute> clear = attributes_of(vertices[1]);
    require(clear.size() == 2 && clear[1].componentCount == 4 && clear[1].offset == 16, "clear: position, colour");
    require(streams_of(vertices[1])[0].stride == kClearVertexStride, "clear stride");
    require_clean();
}

GXM_TEST("a bank that is not resident in Device::bank is refused") {
    shim_reset();
    Fixture f;
    f.open();
    const KeyedDraw d = keyed_fixed_draw();
    TestBank bank;
    bank.add(d.keys, d.inputs);
    f.load_bank(bank);
    // The view points into the bank block; a Device whose bank block is somewhere else cannot keep the programs resident.
    f.device.bank.base = f.device.sequential_indices.base;
    ProgramCache cache(f.device, *f.bank, f.keys, {}, f.stats, f.misses);
    std::string err;
    require(!cache.initialize(err), "the synthetic programs are not inside Device::bank");
    require(contains(err, "resident"), "the error says why: " + err);
}
