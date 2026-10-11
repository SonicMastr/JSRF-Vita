#include <doctest/doctest.h>
#include "gxm/texture_heap.h"
#include "gxm/diagnostic_support.h"
#include <limits>

TEST_CASE("GXM texture backend budgets reject impossible capacities before device allocation") {
    using namespace rhi;
    CHECK(gxm::texture_budget_error({}).empty());
    CHECK(gxm::texture_budget_error({24u<<20,256}).empty());
    CHECK_FALSE(gxm::texture_budget_error({0,128}).empty());
    CHECK_FALSE(gxm::texture_budget_error({4u<<20,0}).empty());
    CHECK_FALSE(gxm::texture_budget_error({(4u<<20)+1,128}).empty());
    CHECK_FALSE(gxm::texture_budget_error({33u<<20,128}).empty());
    CHECK_FALSE(gxm::texture_budget_error({4u<<20,513}).empty());
    GpuOptions options; std::string err;
    CHECK_FALSE(create_gxm_diagnostic_backend(GxmStreamPool::UncachedMain,options,err,{}, {},{0,128}));
    CHECK(err==gxm::texture_budget_error({0,128}));
}
TEST_CASE("GXM texture mapped backing bounds cover writes samples and target attachments") {
    using namespace rhi::gxm;
    TexturePlan plan;
    TextureImage image; image.offset=4u<<20; image.bytes=1024;
    TextureWrite write; write.image=image; plan.writes.push_back(write);
    CHECK(texture_plan_fits(plan,24u<<20));
    CHECK_FALSE(texture_plan_fits(plan,4u<<20));
    plan.writes[0].copy_source=std::numeric_limits<uint32_t>::max();
    CHECK_FALSE(texture_plan_fits(plan,24u<<20));
    plan.writes[0].copy_source.reset();
    plan.writes.clear(); TextureDraw draw{}; draw[3]=image; plan.draws.push_back(draw);
    CHECK_FALSE(texture_plan_fits(plan,4u<<20));
    plan.draws.clear(); TexturePass pass; pass.depth=image; plan.passes.push_back(pass);
    CHECK_FALSE(texture_plan_fits(plan,4u<<20));
    pass.depth.reset(); pass.color=image; plan.passes[0]=pass;
    CHECK_FALSE(texture_plan_fits(plan,4u<<20));
    plan.passes[0].color->offset=std::numeric_limits<uint32_t>::max();
    CHECK_FALSE(texture_plan_fits(plan,24u<<20));
    plan.passes[0].color->offset=(24u<<20)-1024;
    CHECK(texture_plan_fits(plan,24u<<20));
}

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

TEST_CASE("GXM compressed images retain BC blocks and align padded native revisions") {
    for (const auto format : {TextureFormat::BC1,TextureFormat::BC2}) {
        gxm::TextureHeap heap; gxm::TexturePlan plan; std::string err;
        FrameList frame; frame.begin_frame(1);
        const TextureDesc desc{format,9,5,1};
        frame.create_texture(1,desc);
        std::vector<uint8_t> blocks(texture_level_size(desc,0),0);
        frame.update_texture(1,0,blocks.data(),blocks.size());
        frame.begin_pass({},{}); draw_texture(frame,1); frame.end_pass(); frame.present();
        REQUIRE_MESSAGE(heap.prepare(frame,1,0,plan,err),err);
        REQUIRE(plan.draws[0][0]); const auto image=*plan.draws[0][0];
        const uint32_t block_bytes=format==TextureFormat::BC1?8:16;
        CHECK(image.row_bytes==4*block_bytes); CHECK(image.bytes==8*block_bytes);
        CHECK(image.bytes<9*5*4); CHECK(image.offset%16==0);
        FrameList reuse; reuse.begin_frame(2); reuse.begin_pass({},{});
        draw_texture(reuse,1); reuse.end_pass(); reuse.present();
        REQUIRE(heap.prepare(reuse,2,0,plan,err)); CHECK(plan.writes.empty());
        CHECK(plan.draws[0][0]->offset==image.offset);
        FrameList change; change.begin_frame(3);
        change.update_texture(1,0,blocks.data(),blocks.size());
        change.create_texture(2,{TextureFormat::BC1,1,1,1});
        change.begin_pass({},{}); draw_texture(change,1); draw_texture(change,2);
        change.end_pass(); change.present();
        REQUIRE(heap.prepare(change,3,0,plan,err));
        CHECK(plan.draws[0][0]->offset!=image.offset);
        CHECK(plan.draws[1][0]->offset%16==0); CHECK(plan.draws[1][0]->bytes==16);
        CHECK(heap.resident_images()==3);
    }
}

TEST_CASE("GXM compressed upload preserves block bytes in Y-first rectangular Morton order") {
    for (const auto format : {TextureFormat::BC1,TextureFormat::BC2}) for (bool tall : {false,true}) {
        gxm::TextureHeap heap; gxm::TexturePlan plan; std::string err;
        FrameList frame; frame.begin_frame(1);
        frame.create_texture(1,{format,tall?5u:9u,tall?9u:5u,1});
        frame.begin_pass({},{}); draw_texture(frame,1); frame.end_pass(); frame.present();
        REQUIRE(heap.prepare(frame,1,0,plan,err)); const auto image=*plan.draws[0][0];
        const uint32_t block_bytes=format==TextureFormat::BC1?8:16;
        std::vector<uint8_t> source(6*block_bytes);
        for(unsigned block=0;block<6;++block)
            for(unsigned byte=0;byte<block_bytes;++byte) source[block*block_bytes+byte]=uint8_t(32+block*16+byte);
        if(format==TextureFormat::BC2) for(unsigned block=0;block<6;++block) {
            auto* color=source.data()+block*block_bytes+8;
            color[0]=0;color[1]=0xF8;color[2]=0xE0;color[3]=7;
        }
        std::vector<uint8_t> destination(image.bytes+16,0xEE);
        gxm::copy_texture_pixels(image,source.data(),destination.data());
        // Independently enumerated 4x2 and 2x4 block-grid addresses. The
        // incomplete final row/column is padding, not decoded RGBA texels.
        const unsigned wide_order[]={0,3,1,4,2,5,6,6}, tall_order[]={0,2,1,3,4,6,5,6};
        const auto* order=tall?tall_order:wide_order;
        for(unsigned block=0;block<8;++block) for(unsigned byte=0;byte<block_bytes;++byte)
            CHECK(destination[block*block_bytes+byte]==(order[block]==6?0xEE:source[order[block]*block_bytes+byte]));
        for(size_t at=image.bytes;at<destination.size();++at) CHECK(destination[at]==0xEE);
    }
}

TEST_CASE("GXM BC2 encoded normalization preserves four colors and independent alpha") {
    for(bool equal : {false,true}) {
        gxm::TextureImage image{1,{TextureFormat::BC2,4,4,1},0,16,16};
        const uint8_t source[]={0xAA,0x12,0x34,0x56,0x78,0x9A,0xBC,0xDE,
            0xE0,7,uint8_t(equal?0xE0:0),uint8_t(equal?7:0xF8),0xE4,0xE4,0xE4,0xE4};
        uint8_t actual[16]{}; gxm::copy_texture_pixels(image,source,actual);
        for(unsigned i=0;i<8;++i) CHECK(actual[i]==source[i]);
        if(equal) { CHECK(actual[8]==0xE0); CHECK(actual[9]==7); }
        else { CHECK(actual[8]==0); CHECK(actual[9]==0xF8); }
        CHECK(actual[10]==0xE0); CHECK(actual[11]==7);
        // Swapped endpoint palette: green, red, 2/3 green, 2/3 red retain
        // their original selection through selectors 1,0,3,2 (0xB1).
        for(unsigned i=12;i<16;++i) CHECK(actual[i]==(equal?0:0xB1));
    }
}

TEST_CASE("GXM mip chains retain SDK padded base extents and tight encoded level offsets") {
    for (const auto format : {TextureFormat::RGBA8, TextureFormat::BC1, TextureFormat::BC2}) {
        const TextureDesc desc{format,9,5,4};
        gxm::TextureHeap heap; gxm::TexturePlan plan; std::string err;
        FrameList frame; frame.begin_frame(1); frame.create_texture(1,desc);
        frame.begin_pass({},{}); draw_texture(frame,1); frame.end_pass(); frame.present();
        REQUIRE_MESSAGE(heap.prepare(frame,1,0,plan,err),err);
        const auto image=*plan.draws[0][0];
        const uint32_t expected_rgba_offsets[]={0,512,640,704};
        const uint32_t expected_bc_offsets[]={0,64,80,88};
        const uint32_t expected_rgba_bytes[]={512,128,64,32};
        const uint32_t expected_bc_bytes[]={64,16,8,8};
        const auto* offsets=format==TextureFormat::RGBA8?expected_rgba_offsets:expected_bc_offsets;
        const auto* bytes=format==TextureFormat::RGBA8?expected_rgba_bytes:expected_bc_bytes;
        const uint32_t scale=format==TextureFormat::BC2?2:1;
        CHECK(image.bytes==(format==TextureFormat::RGBA8?736:96*scale));
        for(uint32_t mip=0;mip<4;++mip) {
            const auto level=gxm::texture_mip_layout(desc,mip);
            CHECK(level.offset==offsets[mip]*scale); CHECK(level.bytes==bytes[mip]*scale);
            std::vector<uint8_t> source(texture_level_size(desc,mip),uint8_t(0x40+mip));
            // Descending BC2 endpoints avoid the separate palette-normalization path.
            if(format==TextureFormat::BC2) for(size_t at=0;at<source.size();at+=16) {
                source[at+8]=0; source[at+9]=0xF8; source[at+10]=0xE0; source[at+11]=7;
            }
            std::vector<uint8_t> destination(image.bytes+16,0xEE);
            gxm::copy_texture_pixels(image,source.data(),destination.data(),mip);
            for(size_t at=0;at<level.offset;++at) CHECK(destination[at]==0xEE);
            for(size_t at=level.offset+level.bytes;at<destination.size();++at) CHECK(destination[at]==0xEE);
            CHECK(destination[level.offset]==source[0]);
            // BC level one occupies a padded 2x1 block grid although its
            // logical 4x2 image supplies only one block (SDK gxt_util.cpp).
            if(format!=TextureFormat::RGBA8 && mip==1)
                CHECK(destination[level.offset+8*scale]==0xEE);
        }
    }
}

TEST_CASE("GXM partial mip revisions preserve every unchanged level through queued copy on write") {
    gxm::TextureHeap heap; gxm::TexturePlan plan; std::string err;
    const TextureDesc desc{TextureFormat::BC1,9,5,4};
    FrameList first; first.begin_frame(1); first.create_texture(1,desc);
    for(uint32_t mip=0;mip<4;++mip) {
        const std::vector<uint8_t> bytes(texture_level_size(desc,mip),uint8_t(0x10+mip));
        first.update_texture(1,mip,bytes.data(),bytes.size());
    }
    first.begin_pass({},{}); draw_texture(first,1); first.end_pass(); first.present();
    REQUIRE(heap.prepare(first,1,0,plan,err)); const auto old=*plan.draws[0][0];
    FrameList update; update.begin_frame(2); const uint8_t changed[8]={};
    update.update_texture(1,1,changed,sizeof(changed)); update.begin_pass({},{});
    draw_texture(update,1); update.end_pass(); update.present();
    REQUIRE(heap.prepare(update,2,0,plan,err));
    REQUIRE(plan.writes.size()==2); CHECK(plan.writes[0].copy_on_write);
    REQUIRE(plan.writes[0].copy_source); CHECK(*plan.writes[0].copy_source==old.offset);
    CHECK(plan.writes[0].replaced_mip==1); CHECK(plan.writes[1].update==0);
    CHECK(plan.draws[0][0]->offset!=old.offset); CHECK(heap.resident_images()==2);
    const auto current=*plan.draws[0][0];
    std::vector<uint8_t> storage(current.offset+current.bytes+16,0xA5);
    for(uint32_t mip=0;mip<4;++mip) {
        const auto level=gxm::texture_mip_layout(desc,mip);
        std::fill(storage.begin()+old.offset+level.offset,storage.begin()+old.offset+level.offset+level.bytes,uint8_t(0x10+mip));
    }
    CHECK(gxm::initialize_texture_revision(plan.writes[0],storage.data())==80);
    gxm::copy_texture_pixels(current,changed,storage.data()+current.offset,1);
    for(uint32_t mip=0;mip<4;++mip) {
        const auto level=gxm::texture_mip_layout(desc,mip);
        for(uint32_t at=0;at<level.bytes;++at)
            CHECK(storage[current.offset+level.offset+at]==(mip==1?0:uint8_t(0x10+mip)));
        for(uint32_t at=0;at<level.bytes;++at)
            CHECK(storage[old.offset+level.offset+at]==uint8_t(0x10+mip));
    }
    for(size_t at=current.offset+current.bytes;at<storage.size();++at) CHECK(storage[at]==0xA5);
    heap.retire(1); CHECK(heap.resident_images()==1);
    // A completed revision updates in place without copying the chain.
    FrameList next; next.begin_frame(3); next.update_texture(1,3,changed,sizeof(changed));
    next.begin_pass({},{}); draw_texture(next,1); next.end_pass(); next.present();
    REQUIRE(heap.prepare(next,3,2,plan,err)); REQUIRE(plan.writes.size()==1);
    CHECK_FALSE(plan.writes[0].copy_source); CHECK_FALSE(plan.writes[0].copy_on_write);
}

TEST_CASE("GXM mip-chain admission bounds complete storage and rolls back rejected revisions") {
    CHECK(gxm::valid_texture_desc({TextureFormat::RGBA8,4096,1,13}));
    CHECK_FALSE(gxm::valid_texture_desc({TextureFormat::RGBA8,4096,1,14}));
    CHECK_FALSE(gxm::valid_texture_desc({TextureFormat::BC1,1,1,2}));
    CHECK_FALSE(gxm::valid_texture_desc({TextureFormat::RGBA8,9,5,4,TextureUsage::ColorTarget}));
    gxm::TextureHeap heap(96,2); gxm::TexturePlan plan; std::string err;
    FrameList first; first.begin_frame(1); first.create_texture(1,{TextureFormat::BC1,9,5,4});
    first.begin_pass({},{}); draw_texture(first,1); first.end_pass(); first.present();
    REQUIRE(heap.prepare(first,1,0,plan,err)); CHECK(heap.resident_bytes()==96);
    const uint8_t bytes[8]{};
    FrameList update; update.begin_frame(2); update.update_texture(1,3,bytes,sizeof(bytes));
    update.begin_pass({},{}); draw_texture(update,1); update.end_pass(); update.present();
    gxm::TextureFailure failure{};
    CHECK_FALSE(heap.prepare(update,2,0,plan,err,&failure));
    CHECK(failure==gxm::TextureFailure::BudgetExceeded);
    CHECK(heap.resident_bytes()==96); CHECK(heap.resident_images()==1); CHECK(plan.writes.empty());
    // After old fragments complete the same revision updates in place;
    // the failed proposal did not consume its serial or change the texture.
    REQUIRE(heap.prepare(update,2,1,plan,err,&failure));
    CHECK(failure==gxm::TextureFailure::None); REQUIRE(plan.writes.size()==1);
    CHECK_FALSE(plan.writes[0].copy_source); CHECK(heap.resident_bytes()==96);
}

TEST_CASE("GXM filtering admits mixed min mag and retains explicit interpolation") {
    gxm::TextureHeap heap;
    gxm::TexturePlan plan;
    std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    CHECK(gxm::manual_texture_filter({}));
    CHECK(gxm::manual_texture_filter({}));
    Sampler point; point.min = point.mag = Filter::Point; point.mipmaps=false;
    CHECK_FALSE(gxm::manual_texture_filter(point));
    auto frame = reused_texture(false);
    auto mixed = frame.draws()[0]; mixed.textures[0].sampler.mag = Filter::Point;
    FrameList rejected;
    rejected.begin_frame(2); rejected.begin_pass({}, {});
    mixed.vertices = rejected.allocate(mixed.vertices.size);
    rejected.draw(mixed); rejected.end_pass(); rejected.present();
    REQUIRE_MESSAGE(heap.prepare(rejected, 2, 1, plan, err),err);
    CHECK(heap.resident_images() == 1); REQUIRE(plan.draws.size()==1);
    CHECK(gxm::manual_texture_filter(mixed.textures[0].sampler));
}

TEST_CASE("GXM complete sampler admission packs exact LOD and chooses the point fast path") {
    const TextureDesc desc{TextureFormat::BC2,9,5,4};
    Sampler sampler; sampler.min=Filter::Point; sampler.mag=Filter::Linear;
    sampler.u=AddressMode::Mirror; sampler.v=AddressMode::Clamp; sampler.lod_bias=3.0625f;
    const auto values=gxm::texture_sampling(desc,sampler);
    CHECK(values.size==std::array<float,4>{9,5,1,1});
    CHECK(values.filters==std::array<float,4>{0,1,1,3});
    CHECK(values.addressing==std::array<float,4>{1,2,3.0625f,1});
    FrameList frame; frame.begin_frame(1); frame.create_texture(1,desc);
    frame.begin_pass({},{}); draw_texture(frame,1); frame.end_pass(); frame.present();
    auto mixed=frame.draws()[0]; mixed.textures[0].sampler=sampler;
    FrameList admitted; admitted.begin_frame(1); admitted.create_texture(1,desc); admitted.begin_pass({},{});
    mixed.vertices=admitted.allocate(mixed.vertices.size); admitted.draw(mixed); admitted.end_pass(); admitted.present();
    CHECK(gxm::diagnostic_error(admitted).empty());
    sampler.min=sampler.mag=sampler.mip=Filter::Point; sampler.u=sampler.v=AddressMode::Wrap; sampler.lod_bias=0;
    CHECK_FALSE(gxm::manual_texture_filter(sampler));
    sampler.mipmaps=false; sampler.mip=Filter::Linear;
    CHECK_FALSE(gxm::manual_texture_filter(sampler));
    const auto base_only=gxm::texture_sampling(desc,sampler);
    CHECK(base_only.filters[3]==0); CHECK(base_only.addressing[3]==0);
    sampler.lod_bias=std::numeric_limits<float>::quiet_NaN(); mixed.textures[0].sampler=sampler;
    FrameList invalid; invalid.begin_frame(1); invalid.create_texture(1,desc); invalid.begin_pass({},{});
    mixed.vertices=invalid.allocate(mixed.vertices.size); invalid.draw(mixed); invalid.end_pass(); invalid.present();
    CHECK_FALSE(gxm::diagnostic_error(invalid).empty());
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

TEST_CASE("GXM target plans share render and sample storage and preserve independent depth") {
    FrameList frame; frame.begin_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, 17, 13, 1, TextureUsage::ColorTarget});
    frame.create_texture(2, {TextureFormat::D24S8, 17, 13, 1, TextureUsage::DepthTarget});
    frame.create_texture(3, {TextureFormat::RGBA8, 17, 13, 1, TextureUsage::ColorTarget});
    frame.begin_pass({1,2}, {}); frame.end_pass();
    frame.begin_pass({3,2}, {}); frame.end_pass();
    frame.begin_pass({}, {}); draw_texture(frame, 1); frame.end_pass();
    frame.destroy_texture(2); frame.present();
    gxm::TextureHeap heap; gxm::TexturePlan plan; std::string err;
    REQUIRE_MESSAGE(heap.prepare(frame, 1, 0, plan, err), err);
    REQUIRE(plan.passes.size() == 3);
    REQUIRE(plan.passes[0].color); REQUIRE(plan.passes[0].depth);
    REQUIRE(plan.passes[1].color); REQUIRE(plan.passes[1].depth);
    CHECK(plan.passes[0].color->row_bytes == 96);
    CHECK(plan.passes[0].color->bytes == 1248);
    CHECK(plan.passes[0].depth->row_bytes == 128);
    CHECK(plan.passes[0].depth->stencil_offset == 4096);
    CHECK(plan.passes[0].depth->bytes == 5120);
    CHECK(plan.passes[0].depth->offset == plan.passes[1].depth->offset);
    CHECK(plan.passes[0].color->offset != plan.passes[1].color->offset);
    REQUIRE(plan.draws.size() == 1); REQUIRE(plan.draws[0][0]);
    CHECK(plan.draws[0][0]->offset == plan.passes[0].color->offset);
    CHECK(plan.writes.empty()); // GPU first-use clears, no CPU target image fill.
    CHECK_FALSE(plan.passes[2].color); CHECK_FALSE(plan.passes[2].depth);
    CHECK(plan.passes[0].depth->last_fragment == 1);
    heap.retire(0); CHECK(heap.resident_images() == 3);
    heap.retire(1); CHECK(heap.resident_images() == 2);
    CHECK(heap.resident_bytes() == 2496);
}

TEST_CASE("GXM clear-only targets retain bytes until fragments finish and reject pressure atomically") {
    gxm::TextureHeap heap(64, 2); gxm::TexturePlan plan; std::string err;
    FrameList first; first.begin_frame(1);
    first.create_texture(1, {TextureFormat::RGBA8, 1, 1, 1, TextureUsage::ColorTarget});
    ClearOp clear; clear.color = true;
    first.begin_pass({1,0}, clear); first.destroy_texture(1); first.end_pass();
    first.create_texture(2, {TextureFormat::RGBA8, 1, 1, 1, TextureUsage::ColorTarget});
    first.begin_pass({2,0}, clear); first.end_pass(); first.present();
    REQUIRE_MESSAGE(heap.prepare(first, 1, 0, plan, err), err);
    REQUIRE(plan.passes.size() == 2);
    REQUIRE(plan.passes[0].color); REQUIRE(plan.passes[1].color);
    CHECK(plan.passes[0].color->offset != plan.passes[1].color->offset);
    CHECK(heap.resident_images() == 2);
    FrameList next; next.begin_frame(2); next.destroy_texture(2);
    next.create_texture(3, {TextureFormat::RGBA8, 1, 1, 1, TextureUsage::ColorTarget});
    next.begin_pass({3,0}, clear); next.end_pass(); next.present();
    gxm::TextureFailure failure;
    CHECK_FALSE(heap.prepare(next, 2, 0, plan, err, &failure));
    CHECK(failure == gxm::TextureFailure::BudgetExceeded);
    CHECK(plan.passes.empty()); CHECK(plan.draws.empty()); CHECK(plan.writes.empty());
    CHECK(heap.resident_images() == 2);
    REQUIRE_MESSAGE(heap.prepare(next, 2, 1, plan, err), err);
    CHECK(heap.resident_images() == 1); CHECK(heap.resident_bytes() == 32);
    REQUIRE(plan.passes[0].color); CHECK(plan.passes[0].color->offset == 0);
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
        if (invalid == 0) desc.format = TextureFormat(255);
        if (invalid == 1) desc.mip_levels = 3;
        if (invalid == 2) desc.width = 4097;
        if (invalid == 3) { desc.usage = TextureUsage::ColorTarget; desc.format = TextureFormat::D24S8; }
        if (invalid != 4) frame.create_texture(2, desc);
        frame.begin_pass({}, {}); draw_texture(frame, 2); frame.end_pass(); frame.present();
        CHECK_FALSE(heap.prepare(frame, 2, 0, plan, err));
        CHECK_FALSE(err.empty()); CHECK(plan.draws.empty());
        CHECK(heap.resident_images() == 1); CHECK(heap.resident_bytes() == 64);
    }
    CHECK_FALSE(heap.prepare(reused_texture(false), 1, 0, plan, err)); // No repeated submission epoch.
    REQUIRE(heap.prepare(reused_texture(false), 2, 1, plan, err));
}

TEST_CASE("GXM target preflight preserves the existing heap after invalid attachment commands") {
    gxm::TextureHeap heap; gxm::TexturePlan plan; std::string err;
    REQUIRE(heap.prepare(initial_texture(), 1, 0, plan, err));
    for (unsigned invalid = 0; invalid < 5; ++invalid) {
        FrameList frame; frame.begin_frame(2);
        frame.create_texture(2, {TextureFormat::RGBA8, 17, 13, 1, TextureUsage::ColorTarget});
        TextureDesc depth{TextureFormat::D24S8, 17, 13, 1, TextureUsage::DepthTarget};
        if (invalid == 3) depth.width = 16;
        if (invalid == 4) depth.format = TextureFormat::RGBA8;
        frame.create_texture(3, depth);
        if (invalid == 0) {
            std::vector<uint8_t> pixels(17 * 13 * 4);
            frame.update_texture(2, 0, pixels.data(), pixels.size());
        }
        frame.begin_pass({2,3}, {});
        draw_texture(frame, invalid == 1 ? 2 : invalid == 2 ? 3 : 1);
        frame.end_pass(); frame.present();
        CHECK_FALSE(heap.prepare(frame, 2, 0, plan, err));
        CHECK_FALSE(err.empty());
        CHECK(plan.passes.empty()); CHECK(plan.writes.empty()); CHECK(plan.draws.empty());
        CHECK(heap.resident_images() == 1); CHECK(heap.resident_bytes() == 64);
    }
    REQUIRE(heap.prepare(reused_texture(false), 2, 0, plan, err));
}
