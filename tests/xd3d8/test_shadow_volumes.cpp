// The title's stencil shadow volumes and its mid-frame depth/stencil clear, issued the way the game issues them and
// checked where they leave xd3d8: the frame the null backend executes (spec M3b §4.3, survey §2.2, facts note §5, §7,
// §11).
#include <doctest/doctest.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "d3d_fixture.h"
#include "draw_state.h"
#include "shadows.h"

using namespace xd3d8;

namespace {

// D3D_g_RenderState indices (facts note §5).
constexpr DWORD kZFunc = 57, kAlphaBlendEnable = 59, kSrcBlend = 62, kDestBlend = 63, kZWriteEnable = 64,
                kStencilZFail = 68, kStencilPass = 69, kStencilFunc = 70, kStencilRef = 71, kStencilMask = 72,
                kStencilWriteMask = 73, kLighting = 92;

// The NV2A method each of those simple states pushes (facts note §5, the table's "NV2A / setter" column): the game
// passes it to SetRenderState_Simple.
constexpr DWORD kMethodZFunc = 0x354, kMethodAlphaBlendEnable = 0x304, kMethodSrcBlend = 0x344,
                kMethodDestBlend = 0x348, kMethodZWriteEnable = 0x35C, kMethodStencilZFail = 0x374,
                kMethodStencilPass = 0x378, kMethodStencilFunc = 0x364, kMethodStencilRef = 0x368,
                kMethodStencilMask = 0x36C, kMethodStencilWriteMask = 0x360;

// Xbox state values are GL enums (facts note §7).
constexpr DWORD kCmpLessEqual = 0x203, kCmpGreaterEqual = 0x206, kCmpAlways = 0x207;
constexpr DWORD kBlendZero = 0, kBlendOne = 1, kBlendSrcAlpha = 0x302, kBlendInvSrcAlpha = 0x303;
constexpr DWORD kStencilKeep = 0x1E00, kStencilIncrSat = 0x1E02, kStencilDecrSat = 0x1E03;
constexpr DWORD kCullCw = 0x900, kCullCcw = 0x901;
constexpr DWORD kFvfShadowVolume = 0x042;   // XYZ | DIFFUSE, 16 bytes (survey §2.2)
constexpr DWORD kFvfXyzrhwQuad = 0x1C4;     // XYZRHW | DIFFUSE | SPECULAR | TEX1 (survey §2.2, facts note §11)

// A render state below 82 set the way the game's inlined SetRenderState does it (for example 0x00151239-0x001512C7):
// SetRenderState_Simple with ECX = 0x40000 | method (a push-buffer header for one dword of that method), then the
// game's own write of the D3D_g_RenderState slot, which is what xd3d8's draw snapshot reads.
void set_simple_state(DWORD state, DWORD method, DWORD value) {
    D3DDevice_SetRenderState_Simple(0x40000 | method, value);
    detail::shadows().write(detail::kRenderStateBase + state * 4, value);
}

// A deferred render state (82-116): the game writes the slot itself (facts note §5, SetRenderStateNotInline).
void set_deferred_state(DWORD state, DWORD value) {
    detail::shadows().write(detail::kRenderStateBase + state * 4, value);
}

// 0x00151200 with [0x00264D64] == 1 (facts note §11): the first shadow-volume pass. Stencil +1 (saturating) where a
// volume face passes Z GEQUAL, with the colour kept by ZERO/ONE blending and no Z writes.
void shadow_pass_1() {
    set_simple_state(kZFunc, kMethodZFunc, kCmpGreaterEqual);
    D3DDevice_SetRenderState_CullMode(kCullCw);
    set_simple_state(kAlphaBlendEnable, kMethodAlphaBlendEnable, 1);
    set_simple_state(kSrcBlend, kMethodSrcBlend, kBlendZero);
    set_simple_state(kDestBlend, kMethodDestBlend, kBlendOne);
    set_simple_state(kZWriteEnable, kMethodZWriteEnable, 0);
    set_simple_state(kStencilFunc, kMethodStencilFunc, kCmpAlways);
    set_simple_state(kStencilPass, kMethodStencilPass, kStencilIncrSat);
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
}

// 0x001512E0 with [0x00264D64] == 1: the second pass, -1 (saturating) through the other winding.
void shadow_pass_2() {
    set_simple_state(kStencilPass, kMethodStencilPass, kStencilDecrSat);
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
    D3DDevice_SetRenderState_CullMode(kCullCcw);
}

// 0x00151330: the darkening quad's state, the Begin/End quad over the whole screen, then 0x001514EA-0x00151505
// (Z writes back on, stencil off). The colour is the default at 0x00151130, (0, 0, 0, 0.5); diffuse and specular are
// set once before the four vertices (0x001513F8-0x00151409), so they stay current for every vertex.
void darkening_quad() {
    set_simple_state(kSrcBlend, kMethodSrcBlend, kBlendSrcAlpha);
    set_simple_state(kDestBlend, kMethodDestBlend, kBlendInvSrcAlpha);
    set_simple_state(kStencilPass, kMethodStencilPass, kStencilKeep);
    set_simple_state(kStencilFunc, kMethodStencilFunc, kCmpLessEqual);
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
    set_simple_state(kZFunc, kMethodZFunc, kCmpLessEqual);
    D3DDevice_SetRenderState_CullMode(kCullCcw);
    D3DDevice_SetVertexShader(kFvfXyzrhwQuad);
    D3DDevice_Begin(6);                                      // D3DPT_TRIANGLESTRIP
    D3DDevice_SetVertexData4f(3, 0.0f, 0.0f, 0.0f, 0.5f);    // D3DVSDE_DIFFUSE
    D3DDevice_SetVertexData4f(4, 0.0f, 0.0f, 0.0f, 0.0f);    // D3DVSDE_SPECULAR
    const float corners[4][2] = {{0, 0}, {640, 0}, {0, 480}, {640, 480}};
    for (const auto& corner : corners) {
        D3DDevice_SetVertexData2f(9, 0.0f, 0.0f);                          // D3DVSDE_TEXCOORD0
        D3DDevice_SetVertexData4f(-1, corner[0], corner[1], 0.5f, 0.5f);   // D3DVSDE_VERTEX: x, y, z, rhw
    }
    D3DDevice_End();
    set_simple_state(kZWriteEnable, kMethodZWriteEnable, 1);
    D3DDevice_SetRenderState_StencilEnable(0);
}

// One shadow-volume triangle in a vertex buffer: FVF 0x042, a 16-byte vertex {x, y, z, D3DCOLOR}.
D3DVertexBuffer* make_volume_buffer() {
    struct Vertex {
        float x, y, z;
        DWORD diffuse;
    };
    const Vertex vertices[3] = {{0, 0, 0.5f, 0xFF000000}, {1, 0, 0.5f, 0xFF000000}, {0, 1, 0.5f, 0xFF000000}};
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof vertices, 0, kFvfShadowVolume, 0, out(vb)) == kS_OK);
    BYTE* data = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(gp(vb), 0, 0, out(data), 0) == kS_OK);
    std::memcpy(data, vertices, sizeof vertices);
    return vb;
}

void draw_volume(D3DVertexBuffer* vb) {
    D3DDevice_SetVertexShader(kFvfShadowVolume);
    D3DDevice_SetStreamSource(0, gp(vb), 16);
    D3DDevice_DrawVertices(5, 0, 3);   // D3DPT_TRIANGLELIST, one triangle
}

// Which screen-space winding a pipeline culls. rhi names the culled face (Front/Back) relative to front_face; the
// Xbox names the culled winding directly (facts note §5, "Cull and front face"), so compare windings.
enum class Winding { None, Clockwise, CounterClockwise };
Winding culled_winding(const rhi::PipelineState& p) {
    if (p.cull == rhi::CullMode::None) return Winding::None;
    const bool front_is_clockwise = p.front_face == rhi::FrontFace::Clockwise;
    const bool culls_front = p.cull == rhi::CullMode::Front;
    return front_is_clockwise == culls_front ? Winding::Clockwise : Winding::CounterClockwise;
}

// The state both shadow-volume passes share (0x00151200), with the stencil op and culled winding of one pass.
void check_volume_pass(const rhi::PipelineState& p, rhi::StencilOp op, Winding culled) {
    CHECK(p.blend_enable);
    CHECK(p.src == rhi::BlendFactor::Zero);
    CHECK(p.dst == rhi::BlendFactor::One);
    CHECK(p.blend_op == rhi::BlendOp::Add);              // BLENDOP default 0x8006 (facts note §5)
    CHECK(p.color_write_mask == 0xF);                    // COLORWRITEENABLE default 0x01010101
    CHECK(p.depth_enable);                               // ZENABLE 1 with the auto depth buffer
    CHECK(p.depth_func == rhi::CompareFunc::GreaterEqual);
    CHECK_FALSE(p.depth_write);
    CHECK(p.stencil.enable);
    CHECK(p.stencil.func == rhi::CompareFunc::Always);
    CHECK(p.stencil.ref == 1);
    CHECK(p.stencil.read_mask == 0xFF);                  // STENCILMASK default 0xFFFFFFFF, low 8 bits
    CHECK(p.stencil.write_mask == 0xFF);
    CHECK(p.stencil.fail == rhi::StencilOp::Keep);       // STENCILFAIL default KEEP
    CHECK(p.stencil.depth_fail == rhi::StencilOp::Keep); // STENCILZFAIL default KEEP
    CHECK(p.stencil.pass == op);
    CHECK(culled_winding(p) == culled);
}

// The Clear and Draw commands of a frame, in order (the other commands are frame and pass structure).
std::vector<rhi::Command> clears_and_draws(const rhi::FrameList& frame) {
    std::vector<rhi::Command> out;
    for (rhi::Command c : frame.commands())
        if (c == rhi::Command::Clear || c == rhi::Command::Draw) out.push_back(c);
    return out;
}

}  // namespace

TEST_CASE("the title's shadow-volume sequence and its mid-frame Z+stencil clear reach the backend as the game set them") {
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = make_volume_buffer();
    set_deferred_state(kLighting, 0);   // the title's shadow state sets have LIGHTING 0 (facts note §8)

    // One title frame, in the order of survey §2.2.
    D3DDevice_Clear(0, nullptr, 0xF3, 0, 1.0f, 0);   // every frame starts with this clear (survey §1)
    D3DDevice_SetRenderState_StencilEnable(1);       // 0x00151180
    shadow_pass_1();
    draw_volume(vb);
    shadow_pass_2();
    draw_volume(vb);
    darkening_quad();
    D3DDevice_Clear(0, nullptr, 0x03, 0, 1.0f, 0);   // Z + stencil only, before the title-logo overlay
    draw_volume(vb);                                 // stands in for the overlay's first draw
    D3DDevice_Swap(0);

    // Nothing was skipped (spec M3b-D9): four draws executed.
    const detail::DrawStats& stats = detail::device().stats;
    CHECK(stats.executed == 4);
    for (uint64_t skipped : stats.skipped) CHECK(skipped == 0);

    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    auto backend = rhi::create_null_backend();
    std::string err;
    REQUIRE_MESSAGE(backend->execute(frame, err), err);
    const std::vector<rhi::DrawCall>& draws = backend->stats().last_draws;
    REQUIRE(draws.size() == 4);

    SUBCASE("pass 1: INCRSAT, ZERO/ONE, Z GEQUAL without writes, clockwise culled") {
        check_volume_pass(draws[0].pipeline, rhi::StencilOp::IncrementClamp, Winding::Clockwise);
        CHECK(draws[0].program.vertex == rhi::VertexMode::FixedFunction);
    }
    SUBCASE("pass 2: DECRSAT, counter-clockwise culled") {
        check_volume_pass(draws[1].pipeline, rhi::StencilOp::DecrementClamp, Winding::CounterClockwise);
    }
    SUBCASE("the darkening quad: alpha blend where the stencil is at least 1") {
        const rhi::PipelineState& p = draws[2].pipeline;
        CHECK(p.blend_enable);
        CHECK(p.src == rhi::BlendFactor::SrcAlpha);
        CHECK(p.dst == rhi::BlendFactor::OneMinusSrcAlpha);
        CHECK(p.depth_func == rhi::CompareFunc::LessEqual);
        CHECK_FALSE(p.depth_write);
        CHECK(p.stencil.enable);
        // D3D compares ref FUNC stencil: LEQUAL with ref 1 passes where 1 <= stencil, the pixels inside a volume.
        CHECK(p.stencil.func == rhi::CompareFunc::LessEqual);
        CHECK(p.stencil.ref == 1);
        CHECK(p.stencil.pass == rhi::StencilOp::Keep);
        CHECK(culled_winding(p) == Winding::CounterClockwise);
        CHECK(draws[2].program.vertex == rhi::VertexMode::PreTransformed);   // XYZRHW, never lit
        CHECK(draws[2].prim == rhi::Prim::TriangleStrip);
        CHECK(draws[2].count == 4);
        CHECK(draws[2].indices.size == 0);
    }
    SUBCASE("after the quad the game turns stencil off and Z writes back on") {
        CHECK_FALSE(draws[3].pipeline.stencil.enable);
        CHECK(draws[3].pipeline.depth_write);
    }
    SUBCASE("Clear 0x03 is a depth+stencil clear without colour, between the quad and the next draw") {
        // xd3d8 may also record CreateDevice's own Z+stencil clear (0x00192090 step 4, facts note §5) at the start of
        // the first frame, so only the end of the sequence is fixed.
        const std::vector<rhi::Command> order = clears_and_draws(frame);
        const std::vector<rhi::Command> expected_tail = {rhi::Command::Clear, rhi::Command::Draw, rhi::Command::Draw,
                                                         rhi::Command::Draw,  rhi::Command::Clear, rhi::Command::Draw};
        REQUIRE(order.size() >= expected_tail.size());
        const auto tail_start = order.end() - std::ptrdiff_t(expected_tail.size());
        CHECK(std::vector<rhi::Command>(tail_start, order.end()) == expected_tail);
        REQUIRE(frame.clears().size() >= 2);
        const rhi::ClearOp& start = frame.clears()[frame.clears().size() - 2];
        CHECK(start.color);   // 0xF3: colour 0 ...
        CHECK(start.rgba[0] == 0.0f);
        CHECK(start.rgba[3] == 0.0f);
        CHECK(start.depth);   // ... and Z and stencil
        CHECK(start.stencil);
        const rhi::ClearOp& mid = frame.clears().back();
        CHECK_FALSE(mid.color);   // the colour drawn so far must survive
        CHECK(mid.depth);
        CHECK(mid.z == 1.0f);
        CHECK(mid.stencil);
        CHECK(mid.s == 0);
    }
    D3DResource_Release(resource(vb));
}

TEST_CASE("pipeline_state maps every Xbox stencil op and stencil compare function") {
    D3dFixture f;
    create_jsrf_device();
    // Defaults first (facts note §5): stencil off, ALWAYS, ref 0, masks 0xFFFFFFFF -> 0xFF, every op KEEP.
    {
        const rhi::PipelineState p = detail::pipeline_state(detail::device());
        CHECK_FALSE(p.stencil.enable);
        CHECK(p.stencil.func == rhi::CompareFunc::Always);
        CHECK(p.stencil.ref == 0);
        CHECK(p.stencil.read_mask == 0xFF);
        CHECK(p.stencil.write_mask == 0xFF);
        CHECK(p.stencil.pass == rhi::StencilOp::Keep);
    }
    D3DDevice_SetRenderState_StencilEnable(1);
    // STENCILOP (facts note §7): the game uses KEEP, ZERO, REPLACE, INCRSAT and DECRSAT; INVERT, INCR and DECR complete
    // the enum. STENCILFAIL (126) is a complex state with its own setter; STENCILZFAIL and STENCILPASS are simple.
    const struct {
        DWORD xbox;
        rhi::StencilOp op;
    } ops[] = {{0x1E00, rhi::StencilOp::Keep},           {0x0000, rhi::StencilOp::Zero},
               {0x1E01, rhi::StencilOp::Replace},        {0x1E02, rhi::StencilOp::IncrementClamp},
               {0x1E03, rhi::StencilOp::DecrementClamp}, {0x150A, rhi::StencilOp::Invert},
               {0x8507, rhi::StencilOp::IncrementWrap},  {0x8508, rhi::StencilOp::DecrementWrap}};
    for (const auto& o : ops) {
        INFO("Xbox stencil op ", o.xbox);
        set_simple_state(kStencilPass, kMethodStencilPass, o.xbox);
        set_simple_state(kStencilZFail, kMethodStencilZFail, o.xbox);
        D3DDevice_SetRenderState_StencilFail(o.xbox);
        const rhi::PipelineState p = detail::pipeline_state(detail::device());
        CHECK(p.stencil.enable);
        CHECK(p.stencil.pass == o.op);
        CHECK(p.stencil.depth_fail == o.op);
        CHECK(p.stencil.fail == o.op);
    }
    // CMPFUNC (facts note §7): 0x200 NEVER ... 0x207 ALWAYS, in rhi::CompareFunc's order.
    const struct {
        DWORD xbox;
        rhi::CompareFunc func;
    } funcs[] = {{0x200, rhi::CompareFunc::Never},    {0x201, rhi::CompareFunc::Less},
                 {0x202, rhi::CompareFunc::Equal},    {0x203, rhi::CompareFunc::LessEqual},
                 {0x204, rhi::CompareFunc::Greater},  {0x205, rhi::CompareFunc::NotEqual},
                 {0x206, rhi::CompareFunc::GreaterEqual}, {0x207, rhi::CompareFunc::Always}};
    for (const auto& c : funcs) {
        INFO("Xbox compare function ", c.xbox);
        set_simple_state(kStencilFunc, kMethodStencilFunc, c.xbox);
        CHECK(detail::pipeline_state(detail::device()).stencil.func == c.func);
    }
    // The D24S8 buffer has an 8-bit stencil, so ref and masks keep their low 8 bits.
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
    set_simple_state(kStencilMask, kMethodStencilMask, 0xFFFFFF0F);
    set_simple_state(kStencilWriteMask, kMethodStencilWriteMask, 0x000000F0);
    const rhi::PipelineState p = detail::pipeline_state(detail::device());
    CHECK(p.stencil.ref == 1);
    CHECK(p.stencil.read_mask == 0x0F);
    CHECK(p.stencil.write_mask == 0xF0);
}
