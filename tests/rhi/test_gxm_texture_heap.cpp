#include <doctest/doctest.h>
#include "gxm/texture_heap.h"

namespace {
using namespace rhi;
void draw_texture(FrameList& frame, TextureId id) {
    DrawCall draw;
    draw.layout.stride = 48; draw.layout.count = 3;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::Float4, 16};
    draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float4, 32};
    draw.program.stages[0] = {StageOp::SelectArg1, StageArg::Texture, StageArg::Current,
                             StageOp::SelectArg1, StageArg::Texture, StageArg::Current};
    draw.vertices = frame.allocate(3 * 48); draw.count = 3;
    draw.textures[0].texture = id;
    frame.draw(draw);
}
FrameList initial_texture(uint32_t width = 3, uint32_t height = 2) {
    FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, width, height, 1});
    std::vector<uint8_t> rgba(width * height * 4, 128);
    frame.update_texture(1, 0, rgba.data(), rgba.size());
    frame.begin_pass({}, {}); draw_texture(frame, 1); frame.end_pass(); frame.present();
    return frame;
}
FrameList reused_texture(bool update) {
    FrameList frame;
    frame.begin_frame(2);
    if (update) { const uint8_t rgba[24]{}; frame.update_texture(1, 0, rgba, sizeof rgba); }
    frame.begin_pass({}, {}); draw_texture(frame, 1); frame.end_pass(); frame.present();
    return frame;
}
}

TEST_CASE("GXM texture heap pads GPU rows and retains static images without another upload") {
    gxm::TextureHeap heap;
    gxm::TexturePlan plan;
    std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    REQUIRE(plan.draws.size() == 1); REQUIRE(plan.draws[0][0]);
    CHECK(plan.draws[0][0]->row_bytes == 32); CHECK(plan.draws[0][0]->bytes == 64);
    CHECK(plan.draws[0][0]->offset % 16 == 0);
    REQUIRE(plan.writes.size() == 2); CHECK_FALSE(plan.writes[0].update); CHECK(plan.writes[1].update == 0);
    const auto offset = plan.draws[0][0]->offset;
    REQUIRE(heap.prepare(reused_texture(false), 2, 0, plan, err));
    CHECK(plan.writes.empty()); CHECK(plan.draws[0][0]->offset == offset);
    CHECK(heap.resident_images() == 1); CHECK(heap.resident_bytes() == 64);
}

TEST_CASE("GXM linear filtering selects explicit interpolation and rejects mixed min mag atomically") {
    gxm::TextureHeap heap;
    gxm::TexturePlan plan;
    std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    CHECK(gxm::manual_linear_filter(plan.draws[0][0]->desc, {}));
    CHECK(gxm::manual_linear_filter({TextureFormat::RGBA8, 4, 2, 1}, {}));
    Sampler point; point.min = point.mag = Filter::Point;
    CHECK_FALSE(gxm::manual_linear_filter(plan.draws[0][0]->desc, point));
    auto frame = reused_texture(false);
    auto mixed = frame.draws()[0]; mixed.textures[0].sampler.mag = Filter::Point;
    FrameList rejected;
    rejected.begin_frame(2); rejected.begin_pass({}, {});
    mixed.vertices = rejected.allocate(mixed.vertices.size);
    rejected.draw(mixed); rejected.end_pass(); rejected.present();
    CHECK_FALSE(heap.prepare(rejected, 2, 1, plan, err));
    CHECK(err == "GXM mixed min/mag texture filters are not qualified");
    CHECK(heap.resident_images() == 1); CHECK(plan.draws.empty());
    CHECK(heap.prepare(frame, 2, 1, plan, err));
}

TEST_CASE("GXM texture updates copy on write until fragment completion rather than vertex completion") {
    gxm::TextureHeap heap;
    gxm::TexturePlan plan;
    std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    const auto old = plan.draws[0][0]->offset;
    REQUIRE(heap.prepare(reused_texture(true), 2, 0, plan, err));
    const auto current = plan.draws[0][0]->offset;
    CHECK(current != old); CHECK(heap.resident_images() == 2);
    heap.retire(0); CHECK(heap.resident_images() == 2);
    heap.retire(1); CHECK(heap.resident_images() == 1);
    REQUIRE(heap.prepare(reused_texture(true), 3, 2, plan, err));
    CHECK(plan.draws[0][0]->offset == current); CHECK(heap.resident_images() == 1);
    CHECK(plan.writes.size() == 1);
}

TEST_CASE("GXM same-frame texture revisions preserve earlier draws and defer destruction") {
    gxm::TextureHeap heap;
    gxm::TexturePlan plan;
    std::string err;
    auto frame = initial_texture();
    frame.reset(); frame.begin_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, 3, 2, 1});
    const uint8_t rgba[24]{};
    frame.update_texture(1, 0, rgba, sizeof rgba);
    frame.begin_pass({}, {}); draw_texture(frame, 1);
    frame.update_texture(1, 0, rgba, sizeof rgba); draw_texture(frame, 1);
    frame.destroy_texture(1); frame.end_pass(); frame.present();
    REQUIRE(heap.prepare(frame, 1, 0, plan, err));
    REQUIRE(plan.draws.size() == 2);
    CHECK(plan.draws[0][0]->offset != plan.draws[1][0]->offset);
    CHECK(heap.resident_images() == 2);
    heap.retire(1); CHECK(heap.resident_images() == 0);
    CHECK_FALSE(heap.prepare(reused_texture(false), 2, 1, plan, err));
    CHECK(plan.draws.empty());
}

TEST_CASE("GXM texture budget rejection is atomic and later completion permits recovery") {
    gxm::TextureHeap heap(64, 1);
    gxm::TexturePlan plan;
    std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    const auto offset = plan.draws[0][0]->offset;
    gxm::TextureFailure failure;
    CHECK_FALSE(heap.prepare(reused_texture(true), 2, 0, plan, err, &failure));
    CHECK(failure == gxm::TextureFailure::BudgetExceeded);
    CHECK(plan.draws.empty()); CHECK(plan.writes.empty());
    CHECK(heap.resident_images() == 1); CHECK(heap.resident_bytes() == 64);
    REQUIRE(heap.prepare(reused_texture(false), 2, 0, plan, err));
    CHECK(plan.draws[0][0]->offset == offset); CHECK(plan.writes.empty());
    REQUIRE(heap.prepare(reused_texture(true), 3, 2, plan, err, &failure));
    CHECK(failure == gxm::TextureFailure::None);
    CHECK(plan.draws[0][0]->offset == offset);
}

TEST_CASE("GXM texture preflight rejects unknown bindings formats mips and oversized dimensions atomically") {
    gxm::TextureHeap heap;
    gxm::TexturePlan plan;
    std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    for (unsigned invalid = 0; invalid < 5; ++invalid) {
        FrameList frame;
        frame.begin_frame(2);
        TextureDesc desc{TextureFormat::RGBA8, 3, 2, 1};
        if (invalid == 0) desc.format = TextureFormat::BC1;
        if (invalid == 1) desc.mip_levels = 2;
        if (invalid == 2) desc.width = 4097;
        if (invalid == 3) desc.usage = TextureUsage::ColorTarget;
        if (invalid != 4) frame.create_texture(2, desc);
        frame.begin_pass({}, {}); draw_texture(frame, 2); frame.end_pass(); frame.present();
        CHECK_FALSE(heap.prepare(frame, 2, 0, plan, err));
        CHECK_FALSE(err.empty()); CHECK(plan.draws.empty());
        CHECK(heap.resident_images() == 1); CHECK(heap.resident_bytes() == 64);
    }
    CHECK_FALSE(heap.prepare(reused_texture(false), 1, 0, plan, err)); // No repeated submission epoch.
    REQUIRE(heap.prepare(reused_texture(false), 2, 1, plan, err));
}
