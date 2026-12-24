// The decider's answers kept with the mesh (decider_memo.h, JET2_M55_KEPT_ANSWERS): every input a decision reads is in
// the key, so a change of any one of them gives a new answer. Draw records are written by hand as records.h lays them
// out and completed as the recording thread completes them.
#include <doctest.h>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <ostream>
#include <new>
#include <vector>

#include "../../profile/ab_switch.h"
#include "decider.h"
#include "draw_census.h"
#include "objects.h"
#include "region.h"

namespace {

using namespace jet2::gxm;

struct Answer {
    int alpha = 0;   // AlphaDecision, or kLeftOut
    bool blend_off = false, by_region = false;
    bool operator==(const Answer& o) const {
        return alpha == o.alpha && blend_off == o.blend_off && by_region == o.by_region;
    }
};
constexpr int kLeftOut = -1;
Answer decided(AlphaDecision d, bool blend_off = false, bool by_region = false) {
    return Answer{static_cast<int>(d), blend_off, by_region};
}
Answer left_out() { return Answer{kLeftOut, false, false}; }

std::ostream& operator<<(std::ostream& out, const Answer& a) {
    return out << "{alpha " << a.alpha << ", blend_off " << a.blend_off << ", by_region " << a.by_region << "}";
}

// A grid that is opaque but for the cells of `row` and of `column` (-1: none).
std::unique_ptr<AlphaGrid> grid_with(int row, int column, uint32_t serial) {
    auto grid = std::make_unique<AlphaGrid>();
    std::memset(grid->smallest, 255, sizeof grid->smallest);
    for (int i = 0; i < 16; ++i) {
        if (row >= 0) grid->smallest[row][i] = 0;
        if (column >= 0) grid->smallest[i][column] = 0;
    }
    grid->serial = serial;
    return grid;
}

// One draw of one kept mesh, and everything it names.
struct World {
    gpu::Shader vertex, other_vertex, third_vertex, pixel, other_pixel;
    gpu::Texture texture, clear_texture, second, depth;
    gpu::Geometry geometry;
    gpu::State state{};
    gpu::Sampler sampler{};
    PixelFacts facts{};
    VertexAlphaFacts vertex_facts{1, static_cast<uint32_t>(AlphaInput::kFinite)};
    bool has_depth = true, without_blur = true, constants = true;
    gpu::Shader* vertex_now = &vertex;
    gpu::Shader* pixel_now = &pixel;
    gpu::Texture* textures[4] = {&texture, nullptr, nullptr, nullptr};

    World() {
        vertex.ref.mask = 0x7;   // a position, the coordinates (ATTR1) and a colour (ATTR2)
        vertex.vertex_alpha.kind = VertexAlpha::kConstant;
        vertex.coordinates[0] = 1;
        other_vertex.ref.mask = 0x7;
        other_vertex.vertex_alpha.kind = VertexAlpha::kAttribute;
        other_vertex.vertex_alpha.attribute = 2;
        other_vertex.coordinates[0] = 1;
        third_vertex.ref.mask = 0x7;
        third_vertex.vertex_alpha.kind = VertexAlpha::kAttribute;   // the position's w: 1
        third_vertex.coordinates[0] = 1;
        pixel.discard.bits = kAlphaTest;
        pixel.discard.greater = true;
        pixel.formula.known = true;
        pixel.formula.texture[0] = 1;
        pixel.formula.vertex = 1;
        pixel.formula.plain = 1;
        pixel.ref.notest = 0;
        for (gpu::Texture* t : {&texture, &clear_texture, &second}) t->desc.width = t->desc.height = 256;
        texture.min_alpha = second.min_alpha = 255;
        clear_texture.min_alpha = 0;
        for (int slot = 0; slot < 3; ++slot) geometry.min_w[slot] = geometry.max_w[slot] = 1;
        geometry.min_w[2] = 0;   // other_vertex's colour
        geometry.boxes[1] = CoordinateBox{0.1f, 0.1f, 0.2f, 0.2f, true, true};
        state.topology = gpu::TOPOLOGY_TRIANGLES;
        state.depthEnable = state.depthWrite = 1;
        state.srcColour = state.srcAlpha = gpu::BLEND_ONE;
        state.dstColour = state.dstAlpha = gpu::BLEND_ZERO;
        state.blendOp = gpu::OP_ADD;
        for (uint8_t& address : sampler.address) address = gpu::ADDRESS_CLAMP;
        sampler.border[3] = 1;
        facts.bytes = 528;
        facts.factor = 1;
        for (auto& scale : facts.scale) {
            scale[0] = scale[1] = 1;
            scale[2] = 0;
        }
    }

    void blend_over() {   // SRCALPHA/INVSRCALPHA: copies the source at alpha 1, and keeps the target at alpha 0
        state.blendEnable = 1;
        state.srcColour = state.srcAlpha = gpu::BLEND_SRC_ALPHA;
        state.dstColour = state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    }
    // A texture with alpha 0 somewhere whose grid has holes in the last row and column: the box of 0.1 to 0.2 reads none.
    void holed() {
        texture.min_alpha = 0;
        texture.alpha_grid = grid_with(15, 15, 1);
        texture.facts_changed();
    }

    Answer draw(Decider& decider) {
        alignas(8) uint8_t bytes[kMaxDrawRecordBytes] = {};
        DrawRecord& r = *new (bytes) DrawRecord{};
        r.header.type = static_cast<uint16_t>(RecordType::Draw);
        r.vertex_shader.set(vertex_now);
        r.pixel_shader.set(pixel_now);
        r.geometry.set(&geometry);
        r.without_blur = without_blur;
        r.pixel_constants_given = constants;
        r.index_count = 3;
        const bool from_constants = vertex_now->vertex_alpha.kind == VertexAlpha::kConstant;
        r.parts = static_cast<uint8_t>(kDrawTargets | kDrawState | (constants ? kDrawPixelFacts : 0) |
                                       (from_constants ? kDrawVertexAlpha : 0));
        uint8_t* at = bytes + sizeof r;
        const auto put = [&at](const void* from, size_t size) {
            std::memcpy(at, from, size);
            at += size;
        };
        DrawTargets targets{};
        targets.depth.set(has_depth ? &depth : nullptr);
        put(&targets, sizeof targets);
        put(&state, sizeof state);
        for (int unit = 0; unit < 4; ++unit) {
            if (!textures[unit]) continue;
            r.texture_mask |= static_cast<uint8_t>(1 << unit);
            RecordPtr<gpu::Texture> pointer;
            pointer.set(textures[unit]);
            put(&pointer, sizeof pointer);
        }
        r.sampler_mask = r.texture_mask;
        for (int unit = 0; unit < 4; ++unit)
            if (textures[unit]) put(&sampler, sizeof sampler);
        if (constants) put(&facts, sizeof facts);
        if (from_constants) put(&vertex_facts, sizeof vertex_facts);
        r.header.size = static_cast<uint16_t>(at - bytes);
        decider.complete(&r.header);
        if (r.left_out) return left_out();
        return Answer{r.alpha, r.blend_off != 0, r.blend_off_by_region != 0};
    }
};

Decider::Options counting() {
    Decider::Options options;
    options.count = true;
    return options;
}

void end_frame(Decider& decider) {
    EndFrameRecord record{};
    record.header.type = static_cast<uint16_t>(RecordType::EndFrame);
    decider.complete(&record.header);
}

// The draw's answer is `before`, twice (the second kept); after `change` it is `after`. A key without the changed input
// would give `before` again.
void changes(const std::function<void(World&)>& arrange, const std::function<void(World&, Decider&)>& change,
             const Answer& before, const Answer& after) {
    World world;
    arrange(world);
    Decider decider(counting());
    CHECK(world.draw(decider) == before);
    CHECK(world.draw(decider) == before);
    change(world, decider);
    CHECK(world.draw(decider) == after);
    CHECK(world.draw(decider) == after);
    CHECK_FALSE(before == after);   // or the case shows nothing
}

const auto plain = [](World&) {};
using D = AlphaDecision;

}  // namespace

TEST_CASE("decider: a draw of a kept mesh like the one before is answered from the mesh") {
    World world;
    Decider decider(counting());
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    CHECK(decider.counts().answered == 0);
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    CHECK(decider.counts().kept == 3);
    CHECK(decider.counts().answered == 2);
    CHECK(decider.counts().same_as_last == 2);
}

TEST_CASE("decider: a left-out draw stays left out when it is answered from the mesh, and is counted each time") {
    World world;
    world.vertex_facts = {0, static_cast<uint32_t>(AlphaInput::kZero)};
    Decider decider(counting());
    for (int i = 0; i < 3; ++i) CHECK(world.draw(decider) == left_out());
    CHECK(decider.counts().answered == 2);
    CHECK(decider.left_out_draws() == 3);
    EndFrameRecord record{};
    record.header.type = static_cast<uint16_t>(RecordType::EndFrame);
    decider.complete(&record.header);
    CHECK(record.left_out_draws == 3);
    CHECK(record.left_out_indices == 9);
}

TEST_CASE("decider: the programs are in the key") {
    changes(plain, [](World& w, Decider&) { w.vertex_now = &w.other_vertex; }, decided(D::kRemovedOpaque),
            decided(D::kKeptVertex));
    // two programs that differ in nothing but where their colour comes from
    changes([](World& w) { w.vertex_now = &w.third_vertex; },
            [](World& w, Decider&) { w.vertex_now = &w.other_vertex; }, decided(D::kRemovedOpaque),
            decided(D::kKeptVertex));
    changes(plain, [](World& w, Decider&) { w.pixel_now = &w.other_pixel; }, decided(D::kRemovedOpaque),
            decided(D::kNoTest));
}

TEST_CASE("decider: each texture unit's texture is in the key, and what changes in it") {
    changes(plain, [](World& w, Decider&) { w.textures[0] = &w.clear_texture; }, decided(D::kRemovedOpaque),
            decided(D::kKeptTexture));
    for (int unit = 1; unit < 4; ++unit) {
        CAPTURE(unit);
        changes(
            [unit](World& w) {
                w.pixel.formula.texture[unit] = 1;
                w.textures[unit] = &w.second;
            },
            [unit](World& w, Decider&) { w.textures[unit] = &w.clear_texture; }, decided(D::kRemovedOpaque),
            decided(D::kKeptTexture));
    }
    // a scan's result (gpu_gxm.cpp TextureScanned) and a copy onto it change the same texture
    changes(
        plain,
        [](World& w, Decider&) {
            w.texture.min_alpha = 0;
            w.texture.facts_changed();
        },
        decided(D::kRemovedOpaque), decided(D::kKeptTexture));
    changes(
        plain,
        [](World& w, Decider& decider) {
            CopyRecord copy{};
            copy.header.type = static_cast<uint16_t>(RecordType::Copy);
            copy.to.set(&w.texture);
            decider.complete(&copy.header);
        },
        decided(D::kRemovedOpaque), decided(D::kKeptTexture));
    changes([](World& w) { w.holed(); },
            [](World& w, Decider&) {
                w.texture.alpha_grid = grid_with(2, 2, 2);
                w.texture.facts_changed();
            },
            decided(D::kRemovedRegion), decided(D::kKeptRegion));
}

TEST_CASE("decider: a copy that changes nothing leaves the kept answers") {
    World world;
    world.texture.min_alpha = 0;
    Decider decider(counting());
    world.draw(decider);
    CopyRecord copy{};
    copy.header.type = static_cast<uint16_t>(RecordType::Copy);
    copy.to.set(&world.texture);
    decider.complete(&copy.header);
    world.draw(decider);
    CHECK(decider.counts().answered == 1);
}

TEST_CASE("decider: each unit's address modes are in the key") {
    for (int axis = 0; axis < 2; ++axis) {
        CAPTURE(axis);
        changes(
            [axis](World& w) {
                w.holed();
                if (axis == 0) w.geometry.boxes[1] = CoordinateBox{1.1f, 0.1f, 1.2f, 0.2f, true, true};
                if (axis == 1) w.geometry.boxes[1] = CoordinateBox{0.1f, 1.1f, 0.2f, 1.2f, true, true};
                w.sampler.address[axis] = gpu::ADDRESS_WRAP;   // the fraction 0.1 to 0.2: no hole
            },
            [axis](World& w, Decider&) { w.sampler.address[axis] = gpu::ADDRESS_CLAMP; },   // the edge: the hole
            decided(D::kRemovedRegion), decided(D::kKeptRegion));
    }
}

TEST_CASE("decider: a draw with a border sampler is decided each time, the border's alpha as it is") {
    for (int axis = 0; axis < 3; ++axis) {
        CAPTURE(axis);
        World world;
        world.sampler.address[axis] = gpu::ADDRESS_BORDER;
        Decider decider(counting());
        CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
        world.sampler.border[3] = 0;
        CHECK(world.draw(decider) == decided(D::kKeptTexture));
        CHECK(decider.counts().answered == 0);
        CHECK(decider.counts().bordered == 2);
    }
    // from clamped to border
    changes(plain,
            [](World& w, Decider&) {
                w.sampler.address[2] = gpu::ADDRESS_BORDER;
                w.sampler.border[3] = 0;
            },
            decided(D::kRemovedOpaque), decided(D::kKeptTexture));
}

TEST_CASE("decider: the blend's state is in the key") {
    const auto arrange = [](World& w) { w.blend_over(); };
    const Answer off = decided(D::kRemovedOpaque, true), on = decided(D::kRemovedOpaque, false);
    changes(arrange, [](World& w, Decider&) { w.state.blendEnable = 0; }, off, on);
    changes(arrange, [](World& w, Decider&) { w.state.srcColour = gpu::BLEND_DEST_COLOR; }, off, on);
    changes(arrange, [](World& w, Decider&) { w.state.dstColour = gpu::BLEND_ONE; }, off, on);
    changes(arrange, [](World& w, Decider&) { w.state.srcAlpha = gpu::BLEND_ZERO; }, off, on);
    changes(arrange, [](World& w, Decider&) { w.state.dstAlpha = gpu::BLEND_DEST_ALPHA; }, off, on);
    changes(arrange, [](World& w, Decider&) { w.state.blendOp = gpu::OP_MAX; }, off, on);
}

TEST_CASE("decider: what a fragment of alpha 0 would write is in the key") {
    // blended over the target with a texture of alpha 0 somewhere: the test goes while such a fragment writes nothing
    const auto arrange = [](World& w) {
        w.blend_over();
        w.textures[0] = &w.clear_texture;
        w.state.depthEnable = 1;
        w.state.depthWrite = 0;
        w.state.stencilWrite = 0xFF;
    };
    const Answer gone = decided(D::kRemovedBlend), kept = decided(D::kKeptTexture);
    changes(arrange, [](World& w, Decider&) { w.state.depthWrite = 1; }, gone, kept);
    changes(
        [&](World& w) {
            arrange(w);
            w.state.depthEnable = 0;
            w.state.depthWrite = 1;
        },
        [](World& w, Decider&) { w.state.depthEnable = 1; }, gone, kept);
    changes(arrange, [](World& w, Decider&) { w.state.stencilEnable = 1; }, gone, kept);
    changes(
        [&](World& w) {
            arrange(w);
            w.state.stencilEnable = 1;
            w.state.stencilWrite = 0;
        },
        [](World& w, Decider&) { w.state.stencilWrite = 0xFF; }, gone, kept);
    changes(
        [&](World& w) {
            arrange(w);
            w.state.depthWrite = 1;
            w.has_depth = false;
        },
        [](World& w, Decider&) { w.has_depth = true; }, gone, kept);
}

TEST_CASE("decider: the state the decisions do not read is not in the key") {
    World world;
    Decider decider(counting());
    world.draw(decider);
    world.state.writeMask = 7;
    world.state.depthFunc = 3;
    world.state.stencilRead = 9;
    world.state.stencilFail = world.state.stencilDepthFail = world.state.stencilPass = world.state.stencilFunc = 2;
    world.state.cull = 2;
    world.state.depthBias = -5;
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    CHECK(decider.counts().answered == 1);
}

TEST_CASE("decider: how the draw makes triangles of the mesh is in the key") {
    // the box of the coordinates reads the holes, the list's triangles do not
    const auto arrange = [](World& w) {
        w.holed();
        w.geometry.boxes[1] = CoordinateBox{0, 0, 1, 1, true, true};
        TriangleCells cells;
        cells.slot = 1;
        cells.order = CellOrder::kList;
        for (int row = 1; row < 4; ++row) cells.cells.rows[row] = 0x000E;
        w.geometry.triangle_cells = {cells};
    };
    const Answer proven = decided(D::kRemovedTriangles), kept = decided(D::kKeptRegion);
    changes(arrange, [](World& w, Decider&) { w.state.topology = gpu::TOPOLOGY_TRIANGLE_STRIP; }, proven, kept);
    changes(arrange, [](World& w, Decider&) { w.state.wireframe = 1; }, proven, kept);
}

TEST_CASE("decider: the pixel constants' facts are in the key") {
    // the test's reference
    changes(
        [](World& w) {
            w.blend_over();
            w.state.depthWrite = 0;
            w.textures[0] = &w.clear_texture;
        },
        [](World& w, Decider&) { w.facts.reference = 1; }, decided(D::kRemovedBlend), decided(D::kKeptTexture));
    // the texture factor
    changes([](World& w) { w.pixel.formula.factor = 1; }, [](World& w, Decider&) { w.facts.factor = 0.001f; },
            decided(D::kRemovedOpaque), decided(D::kKeptFactor));
    // the texture scale, both axes: ten times takes the coordinates to the edge's holes
    for (int axis = 0; axis < 2; ++axis) {
        CAPTURE(axis);
        changes([](World& w) { w.holed(); }, [axis](World& w, Decider&) { w.facts.scale[0][axis] = 10; },
                decided(D::kRemovedRegion), decided(D::kKeptRegion));
    }
    // the blur, which counts only in a program that blurs
    changes(
        [](World& w) {
            w.holed();
            w.without_blur = false;
        },
        [](World& w, Decider&) { w.facts.scale[0][2] = 1; }, decided(D::kRemovedRegion), decided(D::kKeptTexture));
    changes(
        [](World& w) {
            w.holed();
            w.facts.scale[0][2] = 1;
        },
        [](World& w, Decider&) { w.without_blur = false; }, decided(D::kRemovedRegion), decided(D::kKeptTexture));
    // how far the game's constants go, and whether there are any
    changes([](World& w) { w.holed(); }, [](World& w, Decider&) { w.facts.bytes = 336; },
            decided(D::kRemovedRegion), decided(D::kKeptTexture));
    changes([](World& w) { w.vertex_facts = {0, static_cast<uint32_t>(AlphaInput::kZero)}; },
            [](World& w, Decider&) { w.facts.bytes = 320; }, left_out(), decided(D::kKeptTexture));
    changes([](World& w) { w.holed(); }, [](World& w, Decider&) { w.constants = false; },
            decided(D::kRemovedRegion), decided(D::kKeptTexture));
}

TEST_CASE("decider: pixel constants seen before are the same key again") {
    World world;
    world.pixel.formula.factor = 1;
    Decider decider(counting());
    for (int turn = 0; turn < 3; ++turn) {
        world.facts.factor = 1;
        CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
        world.facts.factor = 0.001f;
        CHECK(world.draw(decider) == decided(D::kKeptFactor));
    }
    CHECK(decider.counts().answered == 4);   // both kept from the first turn on
}

TEST_CASE("decider: the vertex colour's alpha from the constants is in the key, the number and what it is") {
    changes(plain, [](World& w, Decider&) { w.vertex_facts.alpha = 0; }, decided(D::kRemovedOpaque),
            decided(D::kKeptVertex));
    changes([](World& w) { w.vertex_facts.alpha = 0; },
            [](World& w, Decider&) { w.vertex_facts.input = static_cast<uint32_t>(AlphaInput::kZero); },
            decided(D::kKeptVertex), left_out());
}

TEST_CASE("decider: the JET2_GXM_DISCARD switches are in the key") {
    const auto of = [](const Decider::Options& options, World& world) {
        Decider decider(options);
        return world.draw(decider);
    };
    Decider::Options keep, check, keep_blended, drop_blended;
    keep.keep_alpha_test = true;
    check.record_left_out = true;
    keep_blended.blended_test = BlendedTest::kKeep;
    drop_blended.blended_test = BlendedTest::kDrop;
    {
        World w;
        w.constants = false;   // or the second decider's number of the constants would tell the two apart
        CHECK(of({}, w) == decided(D::kKeptTexture));
        CHECK(of(keep, w) == decided(D::kKeptSwitch));
    }
    {
        World w;
        w.vertex_facts = {0, static_cast<uint32_t>(AlphaInput::kZero)};
        CHECK(of({}, w) == left_out());
        CHECK(of(check, w) == decided(D::kDrawsNothing));
    }
    {
        World w;
        w.blend_over();
        CHECK(of({}, w) == decided(D::kRemovedOpaque, true));
        CHECK(of(keep_blended, w) == decided(D::kKeptSwitch));
    }
    {
        World w;
        w.blend_over();
        w.textures[0] = &w.clear_texture;
        CHECK(of({}, w) == decided(D::kKeptTexture));
        CHECK(of(drop_blended, w) == decided(D::kRemovedBlend));
    }
}

TEST_CASE("decider: a mesh drawn twice in a frame in two ways keeps both answers") {
    World world;
    Decider decider(counting());
    for (int frame = 0; frame < 3; ++frame) {
        world.textures[0] = &world.texture;
        CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
        world.textures[0] = &world.clear_texture;
        CHECK(world.draw(decider) == decided(D::kKeptTexture));
        end_frame(decider);
    }
    CHECK(decider.counts().kept == 6);
    CHECK(decider.counts().answered == 4);
    CHECK(decider.counts().same_as_last == 0);
    CHECK(decider.counts().meshes[1] == 3);   // two different inputs, in each frame
    CHECK(decider.counts().meshes[0] == 0);
    world.draw(decider);
    world.draw(decider);
    end_frame(decider);
    CHECK(decider.counts().meshes[0] == 1);
}

TEST_CASE("decider: the count sorts the meshes of a frame by how many different inputs they are drawn with") {
    World world;
    world.pixel.formula.factor = 1;
    Decider decider(counting());
    for (const int inputs : {3, 4, 5, 7}) {
        for (int i = 0; i < inputs; ++i) {
            world.facts.factor = 1.0f - 0.01f * static_cast<float>(i);
            world.draw(decider);
        }
        end_frame(decider);
    }
    end_frame(decider);   // no draws: no mesh
    CHECK(decider.counts().meshes[0] == 0);
    CHECK(decider.counts().meshes[1] == 0);
    CHECK(decider.counts().meshes[2] == 2);
    CHECK(decider.counts().meshes[3] == 2);
}

TEST_CASE("decider: check mode decides both ways and counts a kept answer that differs") {
    World world;
    Decider::Options options;
    options.check = true;
    Decider decider(options);
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    CHECK(decider.counts().answered == 1);
    CHECK(decider.counts().differing == 0);
    world.texture.min_alpha = 0;   // behind the key's back
    CHECK(world.draw(decider) == decided(D::kKeptTexture));   // the decisions' answer is the one given
    CHECK(decider.counts().differing == 1);
    CHECK(world.draw(decider) == decided(D::kKeptTexture));
    CHECK(decider.counts().differing == 1);
}

TEST_CASE("decider: with JET2_M55_KEPT_ANSWERS=0 every draw is decided") {
    setenv("JET2_M55_KEPT_ANSWERS", "0", 1);
    jet2::ab::start([](const char*) {});
    World world;
    Decider decider(counting());
    CHECK(world.draw(decider) == decided(D::kRemovedOpaque));
    world.texture.min_alpha = 0;   // behind the key's back: a kept answer would not see it
    CHECK(world.draw(decider) == decided(D::kKeptTexture));
    CHECK(decider.counts().answered == 0);
    unsetenv("JET2_M55_KEPT_ANSWERS");
    jet2::ab::start([](const char*) {});
    // and on again, answers are kept again
    CHECK(world.draw(decider) == decided(D::kKeptTexture));
    CHECK(world.draw(decider) == decided(D::kKeptTexture));
    CHECK(decider.counts().answered == 1);
}

TEST_CASE("decider: many draws of one mesh with inputs that come back give the decisions' answers") {
    World world;
    world.pixel.formula.factor = 1;
    world.holed();
    Decider::Options options;
    options.check = true;
    Decider decider(options);
    uint32_t state = 12345;
    const auto below = [&state](uint32_t n) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % n;
    };
    for (int turn = 0; turn < 20000; ++turn) {
        switch (below(12)) {
            case 0: world.vertex_now = below(2) ? &world.vertex : &world.other_vertex; break;
            case 1: world.pixel_now = below(4) ? &world.pixel : &world.other_pixel; break;
            case 2: world.textures[0] = below(3) == 0 ? &world.clear_texture : below(2) ? &world.texture : nullptr; break;
            case 3: world.sampler.address[below(2)] = static_cast<uint8_t>(below(4)); break;
            case 4: world.blend_over(); world.state.blendEnable = static_cast<uint8_t>(below(2)); break;
            case 5: world.state.depthWrite = static_cast<uint8_t>(below(2)); break;
            case 6: world.facts.scale[0][below(3)] = static_cast<float>(below(2)); break;
            case 7: world.facts.reference = static_cast<float>(below(2)); break;
            case 8: world.facts.factor = below(2) ? 1.0f : 0.0f; break;
            case 9: world.vertex_facts = {static_cast<float>(below(2)), below(3)}; break;
            case 10: world.without_blur = below(2) != 0; world.has_depth = below(2) != 0; break;
            default: break;
        }
        world.draw(decider);
    }
    CHECK(decider.counts().answered > 2000);
    CHECK(decider.counts().differing == 0);
}
