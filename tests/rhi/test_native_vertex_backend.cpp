// M16-D3: actual backend execution from immutable raw inputs. Synthetic
// geometry only; compare every RGB channel against the owned CPU fallback.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include "frame_arena_bytes.h"
#include <rhi/native_vertices.h>
#include <rhi/vertex_payload.h>
#include "native_vertex_packing.h"
#include <xplat/xplat.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include "../xplat/headless.h"
#include "rhi_test_helpers.h"

namespace {
struct VertexBackendFixture {
    xplat_window* window = nullptr;
    std::unique_ptr<rhi::Backend> backend;
    std::filesystem::path dir;
    std::vector<std::string> lines;
    explicit VertexBackendFixture(bool gpu_vertices = true) {
        uint32_t flags = XPLAT_WINDOW_HIDDEN;
#if !defined(__vita__)
        flags |= XPLAT_WINDOW_OPENGL_ES;
#endif
        window = xplat_window_create_ex("owned GPU vertex backend test",64,64,flags);
        if (skip_without_video(window)) return;
        REQUIRE_MESSAGE(window, xplat_last_error());
#if defined(__vita__)
        dir = std::filesystem::path("ux0:data/jsrf") /
#else
        dir = std::filesystem::temp_directory_path() /
#endif
            ("vertex-backend-" + std::to_string(xplat_monotonic_ns()));
        std::filesystem::create_directories(dir);
        rhi::GpuOptions options;
        for (uint64_t i = 1; i <= 24; ++i) options.probe_frames.push_back(i);
        options.probe_dir = dir.string(); options.experimental_gpu_vertices = gpu_vertices;
        options.log = [this](const std::string& line) { lines.push_back(line); };
        std::string reason;
        backend = rhi::create_gles2_backend(window,options,reason);
        if (!backend && rhi_test::gles2_unavailable(reason)) { MESSAGE(reason); return; }
        REQUIRE_MESSAGE(backend, reason);
    }
    ~VertexBackendFixture() {
        backend.reset(); xplat_window_destroy(window);
        if (!dir.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(dir,ignored);
        }
    }
    void run(const rhi::FrameList& frame) {
        std::string reason;
        REQUIRE_MESSAGE(backend->execute(frame,reason), reason);
    }
    std::vector<uint8_t> rgb(uint64_t number) {
        const auto file = dir / ("frame_" + std::to_string(number) + ".bmp");
        SDL_Surface* image = SDL_LoadBMP(file.string().c_str());
        REQUIRE_MESSAGE(image, SDL_GetError());
        REQUIRE(image->w == 640); REQUIRE(image->h == 480);
        std::vector<uint8_t> bytes(size_t(image->w) * size_t(image->h) * 3);
        for (int y = 0; y < image->h; ++y)
            for (int x = 0; x < image->w; ++x) {
                auto* pixel = bytes.data() + (size_t(y) * size_t(image->w) + size_t(x)) * 3;
                Uint8 alpha = 0;
                if (!SDL_ReadSurfacePixel(image,x,y,&pixel[0],&pixel[1],&pixel[2],&alpha)) {
                    SDL_DestroySurface(image); FAIL("cannot read probe RGB"); return {};
                }
            }
        SDL_DestroySurface(image);
        return bytes;
    }
};
rhi::ClearOp black_clear() {
    rhi::ClearOp result; result.color = result.depth = result.stencil = true;
    result.rgba[3] = 1; return result;
}
rhi::FrameList frame_from_draw(uint64_t number, const rhi::FrameList& bytes, rhi::DrawCall draw) {
    rhi::FrameList frame;
    frame.begin_frame(number); frame.begin_pass(rhi::Target::Backbuffer,black_clear());
    draw.vertices = frame.append(bytes.arena().data() + draw.vertices.offset,draw.vertices.size);
    if (draw.indices.size)
        draw.indices = frame.append(bytes.arena().data() + draw.indices.offset,draw.indices.size);
    frame.draw(draw);
    // The ordinary draw uses arena offsets after the raw/fallback draw.
    // Cover its centre with green while preserving surrounding output.
    auto normal = rhi_test::color_draw(frame,rhi_test::full_screen_triangle(0,1,0,1));
    normal.viewport = {280,200,80,80,0,1};
    frame.draw(normal); frame.end_pass(); frame.present();
    return frame;
}
}

TEST_CASE("NV2A backend GPU vertices match owned CPU pixels across declaration formats and fragment paths") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 3; position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position; color.mac = xshader::MacOp::Mul; color.input_index = 15;
    color.b.type = xshader::RegType::Constant; color.constant_index = -96;
    color.output = xshader::Output::D0; color.final = true;
    xshader::Program original{{position,color}};
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(original,{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    original.code.clear(); // rendering must retain its own instructions
    uint64_t number = 1;
    for (bool combiners : {false,true}) {
        for (const auto type : {rhi::AttribType::Float1,rhi::AttribType::Float2,rhi::AttribType::Float3,
                               rhi::AttribType::Float4,rhi::AttribType::UByte4Norm}) {
            CAPTURE(type); CAPTURE(combiners);
            // Unaligned FLOAT3 position and colour. Declared padding is w=1;
            // the undeclared NV input registers remain zero, independently.
            uint8_t raw[3][33]{};
            const float positions[3][3] = {{0,480,0.5f},{0,-480,0.5f},{1280,480,0.5f}};
            const float channels[4] = {0.8f,0.4f,0.2f,0.6f};
            const uint8_t packed[4] = {204,102,51,153};
            const size_t components = type == rhi::AttribType::Float1 ? 1 :
                type == rhi::AttribType::Float2 ? 2 : type == rhi::AttribType::Float3 ? 3 : 4;
            for (size_t vertex = 0; vertex < 3; ++vertex) {
                std::memcpy(raw[vertex] + 1,positions[vertex],sizeof positions[vertex]);
                std::memcpy(raw[vertex] + 14,type == rhi::AttribType::UByte4Norm ?
                    static_cast<const void*>(packed) : static_cast<const void*>(channels),
                    type == rhi::AttribType::UByte4Norm ? 4 : components * sizeof(float));
            }
            float constants[192][4]{};
            constants[0][0] = 1; constants[0][1] = 0.5f; constants[0][2] = 0.25f; constants[0][3] = 1;
            auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
            REQUIRE(bool(data));
            constants[0][0] = 0; // a delayed draw must see the copied factor
            rhi::FrameList bytes;
            rhi::DrawCall draw;
            draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
            draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
            draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
            draw.program.combiners = combiners;
            if (combiners) {
                draw.combiner.stage_count = 1;
                draw.combiner.rgb_inputs[0] = 0x04200000; draw.combiner.rgb_outputs[0] = 0x00000C00;
                draw.combiner.alpha_inputs[0] = 0x14200000; draw.combiner.alpha_outputs[0] = 0x00000C00;
            }
            draw.layout.stride = 33; draw.layout.count = 2;
            draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float3,1};
            draw.layout.attributes[1] = {rhi::AttribSlot(1),type,14};
            draw.vertices = bytes.append(raw,sizeof raw);
            const uint16_t indices[] = {0xFFFF,0,1,2};
            draw.indices = bytes.append(indices,sizeof indices); draw.first = 1; draw.count = 3;
            std::memset(raw,0,sizeof raw);
            rhi::NativeVertexFallback reference;
            REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(bytes,draw,reference,reason),reason);
            gpu.run(frame_from_draw(number,bytes,draw));
            gpu.run(frame_from_draw(number+1,reference.storage,reference.draw));
            const auto actual = gpu.rgb(number), expected = gpu.rgb(number+1);
            REQUIRE(actual.size() == expected.size());
            int largest_error = 0;
            for (size_t i = 0; i < actual.size(); ++i)
                largest_error = std::max(largest_error,std::abs(int(actual[i]) - int(expected[i])));
            CHECK(largest_error <= 2);
            CHECK(actual[0] >= 202); // catch a blank image that also matched a broken reference
            const size_t centre = (size_t(240)*640+320)*3;
            CHECK(actual[centre] == 0); CHECK(actual[centre+1] == 255);
            number += 2;
        }
    }
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 NV2A GPU draw admitted") != gpu.lines.end());
    CHECK(std::none_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line.find("GLES2 vertex fallback:") != std::string::npos;
    }));
    const std::string totals = "GLES2 vertices: GPU draws 10, CPU fallbacks 0";
    gpu.backend->report_statistics();
    CHECK(std::count(gpu.lines.begin(),gpu.lines.end(),totals) == 1);
    gpu.backend->report_statistics();
    CHECK(std::count(gpu.lines.begin(),gpu.lines.end(),totals) == 1);
    gpu.backend.reset();
    CHECK(std::count(gpu.lines.begin(),gpu.lines.end(),totals) == 1);
}

TEST_CASE("NV2A backend point sizes and exceptional colors stay on GPU with indexed ranges") {
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 3; position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position; color.input_index = 15; color.output = xshader::Output::D0;
    auto size = position; size.input_index = 4; size.output = xshader::Output::Pts; size.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,color,size}}, {}, reason);
    REQUIRE_MESSAGE(shader, reason);
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    struct Raw { float position[4], color[4], size[4]; };
    const Raw raw[] = {
        {{100.53125f,100.53125f,0.5f,1},{1,0,0,1},{3,0,0,1}},
        {{200.53125f,100.53125f,0.5f,1},{1,0,0,1},{7,0,0,1}},
        {{400.53125f,100.53125f,0.5f,1},{1,0,0,1},{11,0,0,1}}};
    rhi::FrameList bytes;
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    draw.prim = rhi::Prim::PointList;
    draw.layout.stride = sizeof(Raw); draw.layout.count = 3;
    REQUIRE(shader->lowered().inputs == std::vector<uint8_t>{3,4,15});
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
    draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float4,32};
    draw.layout.attributes[2] = {rhi::AttribSlot(2),rhi::AttribType::Float4,16};
    draw.vertices = bytes.append(raw, sizeof raw);
    const uint16_t indices[] = {2,0,1};
    draw.indices = bytes.append(indices,sizeof indices); draw.first = 1; draw.count = 2;
    const auto frame = frame_from_draw(1,bytes,draw);
    std::vector<uint8_t> expected;
    {
        VertexBackendFixture cpu(false);
        if (!cpu.backend) return;
        rhi::NativeVertexFallback reference;
        REQUIRE_MESSAGE(rhi::lower_native_vertex_draw_packed(bytes,draw,reference,reference.storage,
            reference.draw,rhi::NativeVertexPacking::Complete,reason),reason);
        cpu.run(frame_from_draw(1,reference.storage,reference.draw)); expected = cpu.rgb(1);
    }
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    gpu.run(frame);
    const auto actual = gpu.rgb(1);
    CHECK(actual == expected);
    // Independent coverage catches two equally broken size-one paths.
    auto red_pixels = [](const std::vector<uint8_t>& rgb, int x) {
        size_t count = 0;
        for (int y = 90; y < 111; ++y) for (int col = x-10; col <= x+10; ++col)
            count += rgb[(size_t(y)*640+size_t(col))*3] == 255;
        return count;
    };
    CHECK(red_pixels(actual,100) == 9); CHECK(red_pixels(actual,200) == 49);
    CHECK(red_pixels(actual,400) == 0);
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 NV2A GPU draw admitted") != gpu.lines.end());
    CHECK(std::none_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line.find("GLES2 vertex fallback:") != std::string::npos;
    }));
    // NV2A color clamping belongs to the GPU shader, including infinity.
    for (size_t vertex = 0; vertex < 3; ++vertex) {
        const float infinity = std::numeric_limits<float>::infinity();
        std::memcpy(bytes.arena_bytes(draw.vertices) + vertex*sizeof(Raw) + offsetof(Raw,color), &infinity, 4);
    }
    gpu.run(frame_from_draw(2,bytes,draw));
    CHECK(gpu.rgb(2) == expected);
    CHECK(std::none_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line.find("GLES2 vertex fallback:") != std::string::npos;
    }));
    // Both exceptional and ordinary inputs reuse the same retained GPU pair.
    std::memcpy(bytes.arena_bytes(draw.vertices),raw,sizeof raw);
    gpu.run(frame_from_draw(3,bytes,draw));
    CHECK(gpu.rgb(3) == expected);
    gpu.backend.reset();
    CHECK(std::count(gpu.lines.begin(),gpu.lines.end(),
        "GLES2 vertices: GPU draws 3, CPU fallbacks 0") == 1);
}

TEST_CASE("NV2A backend fixed point packets reject invalid sizes before rendering") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    struct Raw { float position[4], color[4], size[2]; };
    for (float size : {-1.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        Raw raw{{0,0,0.5f,1},{1,0,0,1},{size,0}};
        rhi::FrameList frame;
        frame.begin_frame(1); frame.begin_pass(rhi::Target::Backbuffer,black_clear());
        rhi::DrawCall draw; draw.program.vertex = rhi::VertexMode::PreTransformed;
        draw.prim = rhi::Prim::PointList; draw.count = 1;
        draw.layout.stride = sizeof raw; draw.layout.count = 3;
        draw.layout.attributes[0] = {rhi::AttribSlot::Position,rhi::AttribType::Float4,0};
        draw.layout.attributes[1] = {rhi::AttribSlot::Diffuse,rhi::AttribType::Float4,16};
        draw.layout.attributes[2] = {rhi::AttribSlot::PointSize,rhi::AttribType::Float1,32};
        draw.vertices = frame.append(&raw,sizeof raw); frame.draw(draw); frame.end_pass(); frame.present();
        std::string reason;
        CHECK_FALSE(gpu.backend->execute(frame,reason));
        CHECK(reason == "point size must be finite and nonnegative");
    }
}

TEST_CASE("NV2A backend executes exceptional constant bits on GPU against explicit CPU reference") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position; color.a.type = xshader::RegType::Constant;
    color.output = xshader::Output::D0; color.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,color}},{},reason);
    REQUIRE(bool(shader));
    uint64_t number = 1;
    for (const uint32_t bits : {0x7FC12345u,0x7F800000u,0xFF800000u,0x00000001u,0x80000001u,0x5E800001u}) {
        CAPTURE(bits);
        float constants[192][4]{};
        std::memcpy(&constants[96][0],&bits,sizeof bits);
        constants[96][1] = 0.5f; constants[96][2] = 0.25f; constants[96][3] = 1;
        auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
        REQUIRE(bool(data));
        uint32_t copied;
        std::memcpy(&copied,data->constants()[0].data(),sizeof copied);
        CHECK(copied == bits);
        rhi::FrameList bytes;
        rhi::DrawCall draw;
        draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
        draw.layout.stride = 12; draw.layout.count = 1;
        draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float3,0};
        const float raw[3][3] = {{0,480,0.5f},{0,-480,0.5f},{1280,480,0.5f}};
        draw.vertices = bytes.append(raw,sizeof raw); draw.count = 3;
        draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
        draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
        CHECK_FALSE(rhi::native_vertex_bindings_supported(bytes,draw,reason));
        CHECK(reason == "exceptional vertex constant requires CPU fallback");
        rhi::NativeVertexFallback reference;
        REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(bytes,draw,reference,reason),reason);
        gpu.run(frame_from_draw(number,bytes,draw));
        gpu.run(frame_from_draw(number+1,reference.storage,reference.draw));
        CHECK(gpu.rgb(number) == gpu.rgb(number+1));
        number += 2;
    }
    CHECK(std::any_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line == "GLES2 NV2A GPU draw admitted";
    }));
    CHECK(std::none_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line.find("GLES2 vertex fallback:") != std::string::npos;
    }));
}

TEST_CASE("NV2A backend exceptional intermediates execute GPU and match explicit CPU pixels") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.output = xshader::Output::Pos; position.output_mask = 15;
    xshader::Instruction reciprocal;
    reciprocal.ilu = xshader::IluOp::Rcp; reciprocal.c.type = xshader::RegType::Constant;
    reciprocal.ilu_temp_mask = 15;
    xshader::Instruction color;
    color.mac = xshader::MacOp::Add; color.a.type = color.c.type = xshader::RegType::Temp;
    color.c.negate = true; color.output = xshader::Output::D0; color.output_mask = 15; color.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,reciprocal,color}},{},reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE(bool(data));
    rhi::FrameList bytes;
    rhi::DrawCall draw; draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.layout.stride = 12; draw.layout.count = 1;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float3,0};
    const float raw[3][3] = {{0,480,.5f},{0,-480,.5f},{1280,480,.5f}};
    draw.vertices = bytes.append(raw,sizeof raw); draw.count = 3;
    draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    rhi::NativeVertexFallback reference;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(bytes,draw,reference,reason),reason);
    gpu.run(frame_from_draw(1,bytes,draw));
    gpu.run(frame_from_draw(2,reference.storage,reference.draw));
    const auto actual = gpu.rgb(1);
    CHECK(actual == gpu.rgb(2));
    REQUIRE(actual.size() >= 3);
    CHECK(actual[0] == 255); CHECK(actual[1] == 255); CHECK(actual[2] == 255);
    CHECK(std::any_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line == "GLES2 NV2A GPU draw admitted";
    }));
    CHECK(std::none_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line.find("GLES2 vertex fallback:") != std::string::npos;
    }));
    gpu.backend->report_statistics();
    CHECK(std::count(gpu.lines.begin(),gpu.lines.end(),"GLES2 vertices: GPU draws 1, CPU fallbacks 0") == 1);
}

TEST_CASE("NV2A backend GPU target conversion uses the offscreen target size exactly once") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position; color.input_index = 1; color.output = xshader::Output::D0; color.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,color}},{},reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader,constants,64,32,1,reason);
    REQUIRE(bool(data));
    rhi::FrameList raw_bytes;
    rhi::DrawCall raw;
    raw.program.vertex = rhi::VertexMode::Nv2a; raw.vertex_data = data;
    raw.layout.stride = 32; raw.layout.count = 2;
    raw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
    raw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float4,16};
    // Non-unit clip w must not multiply the window coordinates twice.
    const rhi_test::ColorVertex vertices[] = {
        {{0,32,0.5f,8},{1,0.5f,0.25f,1}}, {{0,-32,0.5f,8},{1,0.5f,0.25f,1}}, {{128,32,0.5f,8},{1,0.5f,0.25f,1}}};
    raw.vertices = raw_bytes.append(vertices,sizeof vertices); raw.count = 3;
    raw.program.stages[0].color_op = raw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    raw.program.stages[0].color_arg1 = raw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    rhi::NativeVertexFallback reference;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(raw_bytes,raw,reference,reason),reason);
    const auto record = [&](uint64_t n, const rhi::FrameList& bytes, rhi::DrawCall draw) {
        rhi::FrameList frame;
        frame.begin_frame(n);
        const rhi::TextureId target = uint32_t(10+n);
        frame.create_texture(target,{rhi::TextureFormat::RGBA8,64,32,1,rhi::TextureUsage::ColorTarget});
        frame.begin_pass(rhi::Target{target,0},black_clear());
        draw.vertices = frame.append(bytes.arena().data()+draw.vertices.offset,draw.vertices.size);
        frame.draw(draw); frame.end_pass();
        frame.begin_pass(rhi::Target::Backbuffer,black_clear());
        struct Textured { float position[4],uv[2]; };
        const Textured screen[] = {{{-1,-1,0.5f,1},{0,1}},{{-1,3,0.5f,1},{0,-1}},{{3,-1,0.5f,1},{2,1}}};
        rhi::DrawCall sample;
        sample.program.vertex = rhi::VertexMode::PreTransformed;
        sample.program.stages[0].color_op = sample.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
        sample.program.stages[0].color_arg1 = sample.program.stages[0].alpha_arg1 = rhi::StageArg::Texture;
        sample.layout.stride = sizeof(Textured); sample.layout.count = 2;
        sample.layout.attributes[0] = {rhi::AttribSlot::Position,rhi::AttribType::Float4,0};
        sample.layout.attributes[1] = {rhi::AttribSlot::Tex0,rhi::AttribType::Float2,16};
        sample.vertices = frame.append(screen,sizeof screen); sample.count = 3;
        sample.textures[0].texture = target;
        sample.textures[0].sampler.u = sample.textures[0].sampler.v = rhi::AddressMode::Clamp;
        frame.draw(sample); frame.end_pass(); frame.destroy_texture(target); frame.present();
        return frame;
    };
    gpu.run(record(1,raw_bytes,raw));
    gpu.run(record(2,reference.storage,reference.draw));
    const auto actual = gpu.rgb(1), expected = gpu.rgb(2);
    REQUIRE(actual.size() == expected.size());
    int error = 0;
    for (size_t i = 0; i < actual.size(); ++i)
        error = std::max(error,std::abs(int(actual[i])-int(expected[i])));
    CHECK(error <= 2);
    CHECK(actual[(size_t(240)*640+320)*3] == 255);
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 NV2A GPU draw admitted") != gpu.lines.end());
}

TEST_CASE("NV2A backend GPU normalizes stage two texel coordinates after executing the vertex program") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.output = xshader::Output::Pos; position.output_mask = 15;
    auto uv = position; uv.input_index = 1; uv.output = xshader::Output::T2; uv.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,uv}},{},reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE(bool(data));
    struct Raw {float window[4],texel[2];};
    const Raw vertices[] = {{{0,480,0.5f,1},{0,2}},{{0,-480,0.5f,1},{0,-2}},{{1280,480,0.5f,1},{4,2}}};
    rhi::FrameList raw_bytes;
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.layout.stride = sizeof(Raw); draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
    draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float2,16};
    draw.vertices = raw_bytes.append(vertices,sizeof vertices); draw.count = 3;
    draw.vertex_texture_scale[2][0] = draw.vertex_texture_scale[2][1] = 0.5f;
    draw.program.combiners = true; draw.program.combiner_textures = 4;
    draw.combiner.stage_count = 1; draw.combiner.texture_modes[2] = 1;
    draw.combiner.rgb_inputs[0] = 0x0A200000; draw.combiner.rgb_outputs[0] = 0x00000C00;
    draw.combiner.alpha_inputs[0] = 0x1A200000; draw.combiner.alpha_outputs[0] = 0x00000C00;
    rhi::NativeVertexFallback reference;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(raw_bytes,draw,reference,reason),reason);
    const auto record = [&](uint64_t n,const rhi::FrameList& bytes,rhi::DrawCall call) {
        rhi::FrameList frame;
        frame.begin_frame(n);
        const uint8_t texels[] = {255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
        const rhi::TextureId texture = uint32_t(n);
        frame.create_texture(texture,{rhi::TextureFormat::RGBA8,2,2,1});
        frame.update_texture(texture,0,frame.append(texels,sizeof texels));
        frame.begin_pass(rhi::Target::Backbuffer,black_clear());
        call.vertices = frame.append(bytes.arena().data()+call.vertices.offset,call.vertices.size);
        call.textures[2].texture = texture;
        call.textures[2].sampler.u = call.textures[2].sampler.v = rhi::AddressMode::Clamp;
        call.textures[2].sampler.min = call.textures[2].sampler.mag = rhi::Filter::Point;
        frame.draw(call); frame.end_pass(); frame.destroy_texture(texture); frame.present();
        return frame;
    };
    gpu.run(record(1,raw_bytes,draw)); gpu.run(record(2,reference.storage,reference.draw));
    const auto actual = gpu.rgb(1), expected = gpu.rgb(2);
    REQUIRE(actual.size() == expected.size());
    int error = 0;
    for (size_t i = 0; i < actual.size(); ++i)
        error = std::max(error,std::abs(int(actual[i])-int(expected[i])));
    CHECK(error <= 2);
    const size_t top_left = (size_t(120)*640+160)*3;
    const size_t top_right = (size_t(120)*640+480)*3;
    CHECK(actual[top_left] == 255); CHECK(actual[top_left+1] == 0);
    CHECK(actual[top_right] == 0); CHECK(actual[top_right+1] == 255);
}

TEST_CASE("NV2A backend GPU relative constants preserve bounds and old addresses during paired ARL") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction address;
    address.mac = xshader::MacOp::Arl; address.a.type = xshader::RegType::Input;
    address.input_index = 15;
    auto paired = address;
    paired.a.swizzle[0] = 1; // next address differs from the old relative read
    paired.ilu = xshader::IluOp::Mov; paired.c.type = xshader::RegType::Constant;
    paired.relative = true; paired.constant_index = -96;
    paired.output = xshader::Output::D0; paired.output_mask = 15; paired.output_from_ilu = true;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 3; position.output = xshader::Output::Pos; position.output_mask = 15; position.final = true;
    xshader::VertexGlslLimits limits;
    limits.constants = 192; limits.relative_constants = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{address,paired,position}},limits,reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    REQUIRE(shader->lowered().relative_constants);
    uint64_t number = 1;
    for (float index : {0.99f,191.99f,-0.25f,192.25f}) {
        CAPTURE(index);
        float constants[192][4]{};
        constants[0][0] = 1; constants[0][3] = 1;
        constants[191][1] = 1; constants[191][3] = 1;
        auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
        REQUIRE(bool(data));
        std::memset(constants,0,sizeof constants);
        struct Raw {float position[4],address[2];};
        const Raw vertices[] = {{{0,480,0.5f,1},{index,1000}},{{0,-480,0.5f,1},{index,1000}},
                                {{1280,480,0.5f,1},{index,1000}}};
        rhi::FrameList bytes;
        rhi::DrawCall draw;
        draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
        draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
        draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
        draw.layout.stride = sizeof(Raw); draw.layout.count = 2;
        draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
        draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float2,16};
        draw.vertices = bytes.append(vertices,sizeof vertices); draw.count = 3;
        rhi::NativeVertexFallback reference;
        REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(bytes,draw,reference,reason),reason);
        gpu.run(frame_from_draw(number,bytes,draw));
        gpu.run(frame_from_draw(number+1,reference.storage,reference.draw));
        const auto actual = gpu.rgb(number), expected = gpu.rgb(number+1);
        REQUIRE(actual.size() == expected.size());
        int error = 0;
        for (size_t i = 0; i < actual.size(); ++i)
            error = std::max(error,std::abs(int(actual[i])-int(expected[i])));
        CHECK(error <= 2);
        CHECK(actual[0] == (index >= 0 && index < 1 ? 255 : 0));
        CHECK(actual[1] == (index >= 191 && index < 192 ? 255 : 0));
        number += 2;
    }
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 NV2A GPU draw admitted") != gpu.lines.end());
    CHECK(std::none_of(gpu.lines.begin(),gpu.lines.end(),[](const std::string& line) {
        return line.find("GLES2 vertex fallback:") != std::string::npos;
    }));
}

TEST_CASE("NV2A backend GPU determined comparisons retain reciprocal colors without CPU fallback") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    using namespace xshader;
    Instruction position;
    position.mac = MacOp::Mov; position.a.type = RegType::Input;
    position.output = Output::Pos; position.output_mask = 15;
    Instruction compare;
    compare.a.type = RegType::Input; compare.input_index = 1;
    compare.b.type = RegType::Constant; compare.mac_temp_mask = 15;
    Instruction complement;
    complement.mac = MacOp::Add; complement.a.type = RegType::Constant;
    complement.constant_index = 1; complement.c.type = RegType::Temp;
    complement.c.negate = true; complement.mac_temp_mask = 15;
    Instruction color;
    color.ilu = IluOp::Rcp; color.c.type = RegType::Temp;
    color.output = Output::D0; color.output_from_ilu = true;
    color.output_mask = 15; color.final = true;
    uint64_t number = 1;
    for (auto op : {MacOp::Slt,MacOp::Sge}) for (bool inverted : {false,true}) {
        CAPTURE(op); CAPTURE(inverted);
        compare.mac = op;
        Program program{{position,compare}};
        if (inverted) program.code.push_back(complement);
        program.code.push_back(color);
        std::string reason;
        auto shader = rhi::VertexProgramSnapshot::create(program,{},reason);
        REQUIRE_MESSAGE(bool(shader),reason);
        float constants[192][4]{};
        for (auto& lane : constants[96]) lane = 1;
        for (auto& lane : constants[97]) lane = 1;
        auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
        REQUIRE(bool(data));
        struct Raw {float position[4], value[4];};
        Raw vertices[] = {{{0,480,.5f,1},{}},{{0,-480,.5f,1},{}},{{1280,480,.5f,1},{}}};
        const bool below = (op == MacOp::Slt) != inverted;
        for (size_t vertex = 0; vertex < 3; ++vertex)
            for (auto& lane : vertices[vertex].value)
                lane = below ? -float(vertex) : float(vertex)+2;
        rhi::FrameList bytes;
        rhi::DrawCall draw;
        draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
        draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
        draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
        draw.prim = rhi::Prim::TriangleList; draw.count = 3;
        draw.layout.stride = sizeof(Raw); draw.layout.count = 2;
        draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
        draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float4,16};
        draw.vertices = bytes.append(vertices,sizeof(vertices));
        const auto original = test_support::arena_bytes(bytes);
        REQUIRE_MESSAGE(rhi::native_vertex_bindings_supported(bytes,draw,reason),reason);
        rhi::NativeVertexFallback reference;
        REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(bytes,draw,reference,reason),reason);
        gpu.run(frame_from_draw(number,bytes,draw));
        gpu.run(frame_from_draw(number+1,reference.storage,reference.draw));
        const auto actual = gpu.rgb(number), expected = gpu.rgb(number+1);
        REQUIRE(actual.size() == expected.size());
        int error = 0;
        for (size_t i = 0; i < actual.size(); ++i)
            error = std::max(error,std::abs(int(actual[i])-int(expected[i])));
        CHECK(error <= 2);
        CHECK(actual[0] == 255); CHECK(actual[1] == 255); CHECK(actual[2] == 255);
        CHECK(test_support::arena_bytes(bytes) == original);
        number += 2;
    }
    gpu.backend->report_statistics();
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 vertices: GPU draws 4, CPU fallbacks 0") != gpu.lines.end());
}

TEST_CASE("NV2A backend GPU relative constants preserve packed byte addresses at every ARL boundary") {
    VertexBackendFixture gpu;
    if (!gpu.backend) return;
    xshader::Instruction unpack;
    unpack.mac = xshader::MacOp::Mul; unpack.a.type = xshader::RegType::Input;
    unpack.b.type = xshader::RegType::Constant; unpack.input_index = 15;
    unpack.constant_index = -1; unpack.mac_temp = 0; unpack.mac_temp_mask = 8;
    xshader::Instruction address; address.mac = xshader::MacOp::Arl;
    xshader::Instruction color;
    color.mac = xshader::MacOp::Mov; color.a.type = xshader::RegType::Constant;
    color.relative = true; color.constant_index = -96; color.output = xshader::Output::D0; color.output_mask = 15;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 3; position.output = xshader::Output::Pos; position.output_mask = 15; position.final = true;
    xshader::VertexGlslLimits limits; limits.constants = 192; limits.relative_constants = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{unpack,address,color,position}},limits,reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    float constants[192][4]{};
    for (size_t slot = 0; slot < 192; ++slot) {
        // Neighbouring slots have visibly different colours, so an address
        // rounded one below the CPU result cannot hide in a 2/255 tolerance.
        constants[slot][0] = float((slot*37+17)&255)/255.0f;
        constants[slot][1] = float((slot*71+29)&255)/255.0f;
        constants[slot][2] = float((slot*101+53)&255)/255.0f;
        constants[slot][3] = 1;
    }
    constants[95][0] = constants[95][1] = constants[95][2] = constants[95][3] = 255;
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    struct Raw {float position[4]; uint8_t address[4];};
    std::vector<Raw> vertices(256);
    for (size_t byte = 0; byte < vertices.size(); ++byte) {
        vertices[byte] = {{float(byte)+0.53125f,100.53125f,0.5f,1},{uint8_t(byte),0,0,0}};
    }
    rhi::FrameList bytes;
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = draw.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    draw.prim = rhi::Prim::PointList; draw.count = uint32_t(vertices.size());
    draw.layout.stride = sizeof(Raw); draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
    draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::UByte4Norm,16};
    draw.vertices = bytes.append(vertices.data(),vertices.size()*sizeof(Raw));
    rhi::NativeVertexFallback reference;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(bytes,draw,reference,reason),reason);
    gpu.run(frame_from_draw(1,bytes,draw));
    gpu.run(frame_from_draw(2,reference.storage,reference.draw));
    const auto actual = gpu.rgb(1), expected = gpu.rgb(2);
    REQUIRE(actual.size() == expected.size());
    int error = 0;
    size_t coloured = 0;
    for (size_t i = 0; i < actual.size(); ++i) error = std::max(error,std::abs(int(actual[i])-int(expected[i])));
    for (size_t pixel = 0; pixel < expected.size()/3; ++pixel)
        if (expected[pixel*3] != 0 || expected[pixel*3+2] != 0) ++coloured;
    CHECK(error <= 2); CHECK(coloured >= 190);
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 NV2A GPU draw admitted") != gpu.lines.end());
}
