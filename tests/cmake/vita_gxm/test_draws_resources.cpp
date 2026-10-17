// Shim tests of plan Task 30, what a draw takes from the pools: textures and their control words (M17-D7, D8), the frame
// slots and their waits (M17-D2, D5), the opaque-alpha count (M17-D20), and the libgxm calls per draw of a frame with the
// heavy scene's state-change mix (M17-D4).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

#include "draw_fixture.h"
#include "gxm/m17/vita/draw_vita.h"
#include "gxm_shim.h"
#include "gxm_test.h"

using namespace rhi;
using namespace rhi::gxm::m17;
using namespace rhi::gxm::m17::vita;
using namespace t30;

namespace {

void start_rig(Rig& rig, const FrameList& frame) {
    rig.expect(frame);
    std::string err;
    require(rig.start(err), err);
}

void run_ok(Rig& rig, const FrameList& frame) {
    std::string err;
    require(rig.run(frame, err), "frame failed: " + err);
}

const uint8_t* pointer_arg(const GxmCall& call, size_t arg) {
    return reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(call.args[arg]));
}

// The SceGxmTexture a SetFragmentTexture call carried (a control word, copied by value by libgxm).
SceGxmTexture texture_of(const GxmCall& call) {
    const GxmBlob* blob = shim_blob(call, 2);
    require(blob != nullptr && blob->bytes.size() == sizeof(SceGxmTexture), "the call recorded the control word");
    SceGxmTexture texture;
    std::memcpy(&texture, blob->bytes.data(), sizeof texture);
    return texture;
}

// A fixed-function draw whose stage 0 modulates the diffuse colour with `texture`.
DrawCall textured_draw(FrameList& frame, TextureId texture, const Sampler& sampler = Sampler{}) {
    DrawCall draw = fixed_draw(frame);
    StageKey& stage = draw.program.stages[0];
    stage.color_op = StageOp::Modulate;
    stage.color_arg1 = StageArg::Texture;
    stage.color_arg2 = StageArg::Diffuse;
    stage.alpha_op = StageOp::SelectArg1;
    stage.alpha_arg1 = StageArg::Texture;
    draw.textures[0].texture = texture;
    draw.textures[0].sampler = sampler;
    return draw;
}

void add_texture(FrameList& frame, TextureId id, uint8_t alpha = 0x80) {
    frame.create_texture(id, TextureDesc{TextureFormat::RGBA8, 4, 4, 1, TextureUsage::Sampled});
    std::vector<uint8_t> pixels(4 * 4 * 4, 0x40);
    for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = alpha;
    frame.update_texture(id, 0, pixels.data(), pixels.size());
}

}  // namespace

GXM_TEST("textures bind the arena revision with control words from the sampler, once per change") {
    shim_reset();
    Rig rig;
    Sampler clamp;
    clamp.u = clamp.v = rhi::AddressMode::Clamp;
    clamp.min = clamp.mag = Filter::Point;
    FrameList frame = make_frame([&](FrameList& fr) {
        add_texture(fr, 5);
        fr.draw(textured_draw(fr, 5));            // 1: binds
        fr.draw(textured_draw(fr, 5));            // 2: same texture, same sampler: nothing
        fr.draw(textured_draw(fr, 5, clamp));     // 3: same texture, another sampler: another control word
        fr.draw(textured_draw(fr, 0));            // 4: an unbound stage samples the white texel
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall> binds = calls_named("sceGxmSetFragmentTexture", start);
    require(binds.size() == 3, "draws 1, 3 and 4 bind, not " + std::to_string(binds.size()));
    for (const GxmCall& call : binds) require(call.args[1] == 0, "unit 0 (stage 0) only: stage 1 does not read");

    const TextureRevision revision = *rig.arena->revision(5);
    const uint8_t* texels = rig.arena->data(revision);
    const SceGxmTexture first = texture_of(binds[0]);
    require(sceGxmTextureGetData(&first) == texels, "the control word points at the arena revision");
    require(sceGxmTextureGetMinFilter(&first) == SCE_GXM_TEXTURE_FILTER_LINEAR &&
            sceGxmTextureGetMagFilter(&first) == SCE_GXM_TEXTURE_FILTER_LINEAR, "the sampler's filters");
    require(sceGxmTextureGetUAddrMode(&first) == SCE_GXM_TEXTURE_ADDR_REPEAT, "wrap is repeat");
    require(sceGxmTextureGetMipFilter(&first) == SCE_GXM_TEXTURE_MIP_FILTER_DISABLED, "one level: no mip filter");
    const SceGxmTexture second = texture_of(binds[1]);
    require(sceGxmTextureGetData(&second) == texels, "the same texels");
    require(sceGxmTextureGetUAddrMode(&second) == SCE_GXM_TEXTURE_ADDR_CLAMP &&
            sceGxmTextureGetVAddrMode(&second) == SCE_GXM_TEXTURE_ADDR_CLAMP &&
            sceGxmTextureGetMinFilter(&second) == SCE_GXM_TEXTURE_FILTER_POINT, "the clamp-point sampler");
    const SceGxmTexture white = texture_of(binds[2]);
    require(sceGxmTextureGetData(&white) ==
            static_cast<const uint8_t*>(rig.f.device.default_attributes) + kWhiteTexelOffset, "the white texel");
    require(sceGxmTextureGetWidth(&white) == 1 && sceGxmTextureGetHeight(&white) == 1, "1x1");
    // The white texel is four 0xFF bytes in the constant block.
    const uint8_t* texel = static_cast<const uint8_t*>(sceGxmTextureGetData(&white));
    require(texel[0] == 0xFF && texel[1] == 0xFF && texel[2] == 0xFF && texel[3] == 0xFF, "opaque white");
    require_clean();
}

GXM_TEST("a LOD bias that is an eighth goes into the control word") {
    shim_reset();
    Rig rig;
    Sampler biased;
    biased.min = Filter::Point;   // min != mag keeps the bias (M17-D8 rule 1)
    biased.lod_bias = 0.5f;
    FrameList frame = make_frame([&](FrameList& fr) {
        add_texture(fr, 6);
        fr.draw(textured_draw(fr, 6, biased));
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);
    const SceGxmTexture texture = texture_of(calls_named("sceGxmSetFragmentTexture", start)[0]);
    require(sceGxmTextureGetLodBias(&texture) == 35, "0.5 x 8 + 31");
    require_clean();
}

GXM_TEST("an update of an in-flight texture is copy on write because the draw noted its scene") {
    shim_reset();
    Rig rig;
    const FrameList first = make_frame([&](FrameList& fr) {
        add_texture(fr, 7);
        fr.draw(textured_draw(fr, 7));
    });
    start_rig(rig, first);
    run_ok(rig, first);
    const TextureRevision before = *rig.arena->revision(7);
    // The scene that sampled it has been submitted and not completed: the word has not reached its serial.
    const FrameList update = make_frame([&](FrameList& fr) {
        std::vector<uint8_t> pixels(64, 0x11);
        fr.update_texture(7, 0, pixels.data(), pixels.size());
    });
    run_ok(rig, update);
    require(rig.arena->stats().copy_on_write == 1, "the old texels stay for the frame still sampling them");
    require(rig.arena->revision(7)->number != before.number, "a new revision");
    require_clean();
}

GXM_TEST("a frame larger than one slot continues into the next, and a pending slot is waited for by the newest serial") {
    shim_reset();
    Rig rig;
    // Three draws of 384,000 bytes each: two fit a 1 MiB slot, the third continues into the next one.
    const auto big_frame = [] {
        return make_frame([](FrameList& fr) {
            for (int i = 0; i < 3; ++i) fr.draw(fixed_draw(fr, 16000));
        });
    };
    const FrameList one = big_frame();
    start_rig(rig, one);
    run_ok(rig, one);
    require(rig.f.stats.slot_overflows == 1, "the frame spanned two slots: one overflow");
    std::vector<GxmCall> bases;   // stream 0 of each draw
    for (const GxmCall& call : calls_named("sceGxmSetVertexStream"))
        if (call.args[1] == 0) bases.push_back(call);
    require(bases.size() == 3, "three draws");
    const uint8_t* first_slot = static_cast<const uint8_t*>(rig.f.device.frame_slots[0].base);
    const uint8_t* second_slot = static_cast<const uint8_t*>(rig.f.device.frame_slots[1].base);
    require(pointer_arg(bases[1], 2) >= first_slot && pointer_arg(bases[1], 2) < first_slot + (1u << 20),
            "the second draw's vertices are in the first slot");
    require(pointer_arg(bases[2], 2) >= second_slot && pointer_arg(bases[2], 2) < second_slot + (1u << 20),
            "the third draw's vertices are in the second slot");

    // Frame 2 uses the third slot; frame 3 comes round to the first, which frame 1's scene (serial 1) still owns.
    const FrameList two = make_frame([](FrameList& fr) { fr.draw(fixed_draw(fr, 16000)); });
    run_ok(rig, two);
    shim_set_auto_complete_on_wait(true);
    const size_t waits_before = shim_wait_calls();
    const size_t start = shim_calls().size();
    run_ok(rig, big_frame());
    require(shim_wait_calls() == waits_before + 1, "one wait");
    const GxmCall wait = calls_named("sceGxmNotificationWait", start)[0];
    // sceGxmNotificationWait completes only when *address == value: the wait names the newest submitted serial.
    const uint32_t submitted = rig.f.device.serials.submitted - 1;   // frame 3's own scene was submitted after the wait
    const GxmBlob* blob = shim_blob(wait, 0);
    require(blob != nullptr && blob->bytes.size() == sizeof(SceGxmNotification), "the notification was recorded");
    SceGxmNotification recorded;
    std::memcpy(&recorded, blob->bytes.data(), sizeof recorded);
    require(recorded.address == rig.f.device.serials.word && recorded.value == submitted, "address and newest serial");
    require_clean();
}

GXM_TEST("a frame that can never fit fails naming the pool and the bytes") {
    shim_reset();
    Rig rig;
    const FrameList frame = make_frame([](FrameList& fr) { fr.draw(fixed_draw(fr, 60000)); });   // 1,440,000 bytes
    start_rig(rig, frame);
    std::string err;
    require(!rig.run(frame, err), "the draw does not fit a slot");
    require(contains(err, "frame slots") && contains(err, "1440000"), "the error names the pool and the bytes: " + err);
}

GXM_TEST("the opaque-alpha certificate is counted once per draw it holds for") {
    shim_reset();
    Rig rig;
    struct Vertex { float xyz[3]; uint8_t color[4]; float uv[2][2]; };
    const auto opaque_draw = [](FrameList& fr, CompareFunc alpha_test) {
        DrawCall draw;
        draw.program.vertex = VertexMode::FixedFunction;
        draw.program.alpha_test = alpha_test;
        draw.program.tex_source[1] = TexSource::UV1;
        for (int i = 0; i < 2; ++i) {
            StageKey& stage = draw.program.stages[i];
            stage.color_op = stage.alpha_op = StageOp::Modulate;
            stage.color_arg1 = stage.alpha_arg1 = StageArg::Texture;
            stage.color_arg2 = stage.alpha_arg2 = i ? StageArg::Current : StageArg::Diffuse;
            draw.textures[i].texture = 10 + i;
        }
        for (int i : {0, 5, 10, 15}) draw.vertex_uniforms.world_view_proj[i] = 1;   // identity: the triangle is on screen
        draw.layout = {sizeof(Vertex), 4, {{AttribSlot::Position, AttribType::Float3, 0},
                                           {AttribSlot::Diffuse, AttribType::UByte4Norm, 12},
                                           {AttribSlot::Tex0, AttribType::Float2, 16},
                                           {AttribSlot::Tex1, AttribType::Float2, 24}}};
        const Vertex vertices[3] = {{{-1, -1, 0}, {20, 40, 60, 255}, {{0, 0}, {0, 0}}},
                                    {{1, -1, 0}, {60, 40, 20, 255}, {{1, 0}, {1, 0}}},
                                    {{0, 1, 0}, {40, 20, 60, 255}, {{0.5f, 1}, {0.5f, 1}}}};
        draw.vertices = fr.append(vertices, sizeof vertices);
        draw.count = 3;
        return draw;
    };
    FrameList frame = make_frame([&](FrameList& fr) {
        add_texture(fr, 10, 255);                          // opaque levels
        add_texture(fr, 11, 255);
        fr.draw(opaque_draw(fr, CompareFunc::Greater));    // certified
        fr.draw(opaque_draw(fr, CompareFunc::Greater));    // certified
        fr.draw(opaque_draw(fr, CompareFunc::Always));     // no alpha test: not the certificate's material
    });
    start_rig(rig, frame);
    run_ok(rig, frame);
    require(rig.f.stats.opaque_alpha_draws == 2, "GXM opaque alpha: 2 draws without fragment discard, not " +
                                                     std::to_string(rig.f.stats.opaque_alpha_draws));
    require(rig.emitter->opaque_counter().certified() == 2, "the shared counter agrees");
    require_clean();

    // A texture with a non-opaque level voids it.
    shim_reset();
    Rig other;
    FrameList translucent = make_frame([&](FrameList& fr) {
        add_texture(fr, 10, 255);
        add_texture(fr, 11, 200);
        fr.draw(opaque_draw(fr, CompareFunc::Greater));
    });
    start_rig(other, translucent);
    run_ok(other, translucent);
    require(other.f.stats.opaque_alpha_draws == 0, "not certified");
}

GXM_TEST("calls per draw in a frame with the heavy scene's state-change mix") {
    shim_reset();
    Rig rig;
    // Per frame in the heavy scene (notes/2026-10-17-m17-gxm-spikes.md, Census): 576.5 draws; 189.6 program, 428.3 texture,
    // 9.0 blend, 6.0 depth and 261.8 uniform-buffer changes (vertex 261.8 of which 28.2 fragment). Each count is spread
    // evenly over the draws.
    constexpr int kDraws = 576, kPrograms = 190, kTextures = 428, kBlends = 9, kDepths = 6, kVertexBlocks = 234,
                  kFragmentBlocks = 28;
    const auto step = [&](int index, int changes) { return index * changes / kDraws; };   // increments `changes` times
    const auto add_draws = [&](FrameList& fr) {
        for (int i = 0; i < kDraws; ++i) {
            DrawCall draw = textured_draw(fr, 100 + TextureId(step(i, kTextures) % 6));
            const int program = step(i, kPrograms);
            draw.program.lighting = (program & 1) != 0;                              // four vertex programs ...
            draw.program.tex_matrix[0] = (program & 2) != 0;
            draw.program.alpha_test = program % 3 == 0 ? CompareFunc::Always : program % 3 == 1 ? CompareFunc::Greater
                                                                                                : CompareFunc::Less;   // ... three fragment programs
            draw.pixel_uniforms.alpha_ref = float(step(i, kFragmentBlocks)) / 64.0f;
            draw.vertex_uniforms.world_view_proj[0] = float(step(i, kVertexBlocks));
            draw.pipeline.blend_enable = step(i, kBlends) % 2 == 1;
            draw.pipeline.src = BlendFactor::SrcAlpha;
            draw.pipeline.dst = BlendFactor::OneMinusSrcAlpha;
            draw.pipeline.depth_enable = step(i, kDepths) % 2 == 1;
            fr.draw(draw);
        }
    };
    const FrameList frame = make_frame([&](FrameList& fr) {
        for (TextureId id = 100; id < 106; ++id) add_texture(fr, id);
        add_draws(fr);
    });
    start_rig(rig, frame);
    const size_t cold_start = shim_calls().size();
    run_ok(rig, frame);
    const size_t cold_total = shim_calls().size() - cold_start;
    // The same draws again (the textures exist now): every program is patched and every control word made, the steady state.
    const size_t start = shim_calls().size();
    run_ok(rig, make_frame(add_draws));

    std::map<std::string, size_t> counts;
    for (size_t i = start; i < shim_calls().size(); ++i) ++counts[shim_calls()[i].name];
    const size_t total = shim_calls().size() - start;
    std::printf("      libgxm calls for %d draws: %zu, %.2f per draw (%.2f on the first frame, which patches and prepares)\n",
                kDraws, total, double(total) / kDraws, double(cold_total) / kDraws);
    for (const auto& entry : counts) std::printf("        %-44s %5zu\n", entry.first.c_str(), entry.second);

    require(counts["sceGxmDraw"] == kDraws, "one sceGxmDraw per draw");
    require(counts["sceGxmSetVertexStream"] >= kDraws, "the stream base moves with every draw");
    // Only changed state is emitted: the call counts follow the changes, not the draws.
    require(counts["sceGxmSetFragmentTexture"] >= size_t(kTextures - 1) && counts["sceGxmSetFragmentTexture"] <= size_t(kTextures + 1),
            "one texture bind per texture change");
    require(counts["sceGxmSetVertexProgram"] >= size_t(kPrograms - 1) && counts["sceGxmSetVertexProgram"] <= size_t(kPrograms + 1),
            "one vertex program per program change");
    require(counts["sceGxmSetFrontDepthFunc"] <= size_t(kDepths + 2) && counts["sceGxmSetFrontDepthFunc"] >= size_t(kDepths - 1),
            "depth is set when it changes");
    require(counts["sceGxmSetViewport"] == 1 && counts["sceGxmSetCullMode"] == 0 && counts["sceGxmSetFrontStencilFunc"] == 0,
            "the new scene sets the viewport; cull and stencil survived the scene");
    require(counts["sceGxmShaderPatcherCreateVertexProgram"] == 0 && counts["sceGxmTextureInitSwizzled"] == 0,
            "nothing is patched or prepared in the steady state");
    require(double(total) / kDraws < 8.0, "a handful of calls per draw");
    require_clean();
}

GXM_TEST("a non-indexed draw over 65,536 vertices is split at a primitive boundary, each piece with its own stream base") {
    shim_reset();
    Rig rig;
    const auto position_only = [](FrameList& fr, Prim prim, uint32_t vertices) {
        DrawCall draw = fixed_draw(fr, 1);
        draw.prim = prim;
        draw.layout.stride = 12;
        draw.layout.count = 1;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
        std::vector<uint8_t> bytes(size_t(vertices) * 12, 0x5A);
        draw.vertices = fr.append(bytes.data(), bytes.size());
        draw.count = vertices;
        return draw;
    };
    FrameList frame = make_frame([&](FrameList& fr) {
        fr.draw(position_only(fr, Prim::TriangleList, 70002));    // pieces of 65,535 and 4,467 vertices
        fr.draw(position_only(fr, Prim::TriangleStrip, 70000));   // pieces restart at an even vertex and overlap by 2
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall> draws = calls_named("sceGxmDraw", start);
    require(draws.size() == 4, "two pieces for each draw");
    require(draws[0].args[4] == 65535 && draws[1].args[4] == 70002 - 65535, "triangle list pieces");
    require(draws[2].args[4] == 65536 && draws[3].args[4] == 70000 - 65534, "strip pieces overlap by two vertices");
    std::vector<const uint8_t*> bases;
    for (const GxmCall& call : calls_named("sceGxmSetVertexStream", start))
        if (call.args[1] == 0) bases.push_back(pointer_arg(call, 2));
    require(bases.size() == 4, "every piece sets its stream base");
    require(bases[1] - bases[0] == 65535 * 12, "the second piece starts at its first vertex");
    require(bases[3] - bases[2] == 65534 * 12, "a strip's second piece starts at an even vertex");
    require(rig.f.stats.split_draws == 2, "both splits are counted");
    require_clean();
}

namespace {
class FakeTargets : public ColorTargetSource {
public:
    bool color_target(TextureId id, ColorTargetView& view) const override {
        if (id != 50) return false;
        view = ColorTargetView{pixels.data(), 640, 480, generation};
        return true;
    }
    std::vector<uint8_t> pixels = std::vector<uint8_t>(64);
    uint64_t generation = 1;
};
}  // namespace

GXM_TEST("a colour target is sampled in place as a LINEAR texture, Mirror becoming Clamp") {
    shim_reset();
    Rig rig;
    FakeTargets targets;
    Sampler mirror;
    mirror.u = rhi::AddressMode::Mirror;
    mirror.v = rhi::AddressMode::Wrap;
    mirror.mipmaps = false;
    FrameList frame = make_frame([&](FrameList& fr) {
        fr.create_texture(50, TextureDesc{TextureFormat::RGBA8, 640, 480, 1, TextureUsage::ColorTarget});
        fr.draw(textured_draw(fr, 50, mirror));
    });
    start_rig(rig, frame);
    rig.emitter->set_color_targets(&targets);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall> binds = calls_named("sceGxmSetFragmentTexture", start);
    require(binds.size() == 1, "one bind");
    const SceGxmTexture texture = texture_of(binds[0]);
    require(sceGxmTextureGetType(&texture) == SCE_GXM_TEXTURE_LINEAR, "a linear texture over the target's own memory");
    require(sceGxmTextureGetData(&texture) == targets.pixels.data(), "no copy");
    require(sceGxmTextureGetWidth(&texture) == 640 && sceGxmTextureGetHeight(&texture) == 480, "the target's size");
    require(sceGxmTextureGetUAddrMode(&texture) == SCE_GXM_TEXTURE_ADDR_CLAMP,
            "a LINEAR texture has no MIRROR: the shader folds the coordinate and the word clamps");
    require(sceGxmTextureGetVAddrMode(&texture) == SCE_GXM_TEXTURE_ADDR_REPEAT, "wrap is repeat");
    require_clean();
}
