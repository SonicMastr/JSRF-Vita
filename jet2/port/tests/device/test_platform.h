// The device's test harness: a RenderPlatform whose render thread plays the real ring into a Sink that keeps a copy of
// every call, over host memory in place of GPU memory, with a shader bank made by hand.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "alpha.h"
#include "bank_image.h"
#include "decode.h"
#include "fake_memory.h"
#include "gpu_gxm.h"
#include "texture_data.h"

namespace device_test {

using jet2::gxm::GxmDevice;

// One Sink call, with copies of everything its pointers named.
struct Call {
    std::string op;
    gpu::Texture* texture = nullptr;  // the target of clears, the destination of copies
    gpu::Texture* source = nullptr;
    gpu::Shader* shader = nullptr;
    gpu::Geometry* geometry = nullptr;
    // of a draw
    gpu::Texture* colour = nullptr;
    gpu::Texture* depth = nullptr;
    gpu::Texture* textures[4] = {};
    gpu::Sampler samplers[4] = {};
    gpu::Shader* vertex_shader = nullptr;
    gpu::Shader* pixel_shader = nullptr;
    const uint8_t* vertex_constants_at = nullptr;
    const uint8_t* pixel_constants_at = nullptr;
    std::vector<uint8_t> vertex_constants, pixel_constants, vertices;
    std::vector<uint8_t> vertex_constants_whole;   // the row check's second block; empty without
    std::vector<uint32_t> indices;
    uint32_t stride = 0, index_count = 0, frame = 0;
    bool without_blur = false;
    bool without_scale = false;
    bool blend_off = false, blend_off_by_region = false;
    uint8_t alpha = 0;   // jet2::gxm::AlphaDecision
    bool cut = false;    // the runs were tested: only `ranges` of the indices are drawn
    std::vector<jet2::gxm::DrawRange> ranges;
    // of creations
    gpu::TextureDesc desc;
    std::vector<uint8_t> data;
    jet2::gxm::TextureFacts facts;   // of texture_scanned
};

// What the render thread was given to work with, and what it saw.
struct Render {
    std::mutex mutex;
    std::vector<Call> calls;
    std::atomic<bool> complete_on_present{true};
    std::atomic<bool> hold_present{false};  // the render thread waits inside present() while this stands
    jet2::gxm::GpuProgress* progress = nullptr;
    std::atomic<uint32_t>* vertex_job_us = nullptr;   // what the render side publishes, set by hand (scene_times.h)
    jet2::gxm::ResourceWorker* worker = nullptr;
    jet2::gxm::Staging* staging = nullptr;
    const jet2::gxm::Bank* bank = nullptr;
    jet2::gxm::ScanQueue* scans = nullptr;   // the device's, while it has a scan thread
    uint32_t width = 0, height = 0;
    uint32_t left_out_draws = 0, left_out_indices = 0;   // Sink::left_out, over all frames
    uint32_t cells_meshes = 0, cells_bytes = 0;           // Sink::cells_held, of the last frame

    std::vector<std::string> ops() {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::string> names;
        for (const Call& call : calls) names.push_back(call.op);
        return names;
    }
    std::vector<Call> named(const char* op) {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<Call> found;
        for (const Call& call : calls)
            if (call.op == op) found.push_back(call);
        return found;
    }
    void clear() {
        std::lock_guard<std::mutex> lock(mutex);
        calls.clear();
    }
};

class CopyingSink : public jet2::gxm::Sink {
public:
    explicit CopyingSink(Render& render) : render_(render) {}

    void create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* data) override {
        Call call = make("create_texture");
        call.texture = texture;
        call.desc = desc;
        if (data) {
            const auto* bytes = static_cast<const uint8_t*>(data);
            call.data.assign(bytes, bytes + jet2::gxm::texture_data_bytes(desc));
        }
        render_.worker->convert_texture(*texture, data, *render_.staging);
        add(std::move(call));
    }
    void release_texture(gpu::Texture* texture) override {
        Call call = make("release_texture");
        call.texture = texture;
        add(std::move(call));
    }
    void clear_colour(gpu::Texture* target, const float*, const RECT*, uint32_t) override {
        Call call = make("clear_colour");
        call.texture = target;
        add(std::move(call));
    }
    void clear_depth(gpu::Texture* target, bool, bool, float, uint8_t) override {
        Call call = make("clear_depth");
        call.texture = target;
        add(std::move(call));
    }
    void copy(gpu::Texture* to, gpu::Texture* from) override {
        Call call = make("copy");
        call.texture = to;
        call.source = from;
        add(std::move(call));
    }
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) override {
        Call call = make("read");
        call.texture = texture;
        add(std::move(call));
        width = 2;
        height = 1;
        pixels = {1, 2, 3, 4, 5, 6, 7, 8};
        return true;
    }
    void create_shader(gpu::Shader* shader, gpu::Stage, uint16_t) override {
        Call call = make("create_shader");
        call.shader = shader;
        add(std::move(call));
    }
    void release_shader(gpu::Shader* shader) override {
        Call call = make("release_shader");
        call.shader = shader;
        add(std::move(call));
    }
    void create_geometry(gpu::Geometry* geometry, const float*, uint32_t stride, uint32_t, const uint32_t*, uint32_t,
                         void* block) override {
        Call call = make("create_geometry");
        call.geometry = geometry;
        call.stride = stride;
        render_.worker->write_geometry(*geometry, block, *render_.staging);
        add(std::move(call));
    }
    void release_geometry(gpu::Geometry* geometry) override {
        Call call = make("release_geometry");
        call.geometry = geometry;
        add(std::move(call));
    }
    void draw(const jet2::gxm::SinkDraw& d) override {
        Call call = make("draw");
        call.colour = d.colour;
        call.depth = d.depth;
        for (int i = 0; i < 4; i++) {
            call.textures[i] = d.textures[i];
            if (d.samplers[i]) call.samplers[i] = *d.samplers[i];
        }
        call.vertex_shader = d.vertex_shader;
        call.pixel_shader = d.pixel_shader;
        call.geometry = d.geometry;
        call.vertex_constants_at = d.vertex_constants;
        call.pixel_constants_at = d.pixel_constants;
        copy_bytes(call.vertex_constants, d.vertex_constants, d.vertex_constant_bytes);
        copy_bytes(call.vertex_constants_whole, d.vertex_constants_whole,
                   d.vertex_constants_whole ? d.vertex_constant_bytes : 0);
        copy_bytes(call.pixel_constants, d.pixel_constants, d.pixel_constant_bytes);
        copy_bytes(call.vertices, d.vertices, d.vertices ? d.stride * d.vertex_count : 0);
        for (uint32_t i = 0; d.indices && i < d.index_count; i++)
            call.indices.push_back(d.index32 ? static_cast<const uint32_t*>(d.indices)[i]
                                             : static_cast<const uint16_t*>(d.indices)[i]);
        call.stride = d.stride;
        call.index_count = d.index_count;
        call.without_blur = d.without_blur;
        call.without_scale = d.without_scale;
        call.blend_off = d.blend_off;
        call.blend_off_by_region = d.blend_off_by_region;
        call.alpha = d.alpha;
        call.cut = d.ranges != nullptr;
        if (call.cut) call.ranges.assign(d.ranges, d.ranges + d.range_count);
        add(std::move(call));
    }
    void texture_scanned(gpu::Texture* texture, const jet2::gxm::TextureFacts& facts) override {
        Call call = make("texture_scanned");
        call.texture = texture;
        call.facts = facts;
        add(std::move(call));
    }
    void cells_held(uint32_t meshes, uint32_t bytes) override {
        std::lock_guard<std::mutex> lock(render_.mutex);
        render_.cells_meshes = meshes;
        render_.cells_bytes = bytes;
    }
    void left_out(uint32_t draws, uint32_t indices) override {
        std::lock_guard<std::mutex> lock(render_.mutex);
        render_.left_out_draws += draws;
        render_.left_out_indices += indices;
    }
    void end_frame(gpu::Texture* back, uint32_t, uint32_t, uint32_t frame) override {
        Call call = make("end_frame");
        call.texture = back;
        call.frame = frame;
        add(std::move(call));
    }
    void present(uint32_t frame) override {
        while (render_.hold_present.load()) std::this_thread::yield();
        Call call = make("present");
        call.frame = frame;
        add(std::move(call));
        if (render_.complete_on_present) render_.progress->complete(frame);
    }
    void set_vsync(bool) override { add(make("set_vsync")); }
    void shutdown() override { add(make("shutdown")); }

private:
    static Call make(const char* op) {
        Call call;
        call.op = op;
        return call;
    }
    static void copy_bytes(std::vector<uint8_t>& to, const uint8_t* from, uint32_t bytes) {
        if (from) to.assign(from, from + bytes);
    }
    void add(Call call) {
        std::lock_guard<std::mutex> lock(render_.mutex);
        render_.calls.push_back(std::move(call));
    }
    Render& render_;
};

// Which thread scans new textures and meshes (scan_queue.h): none, so that the device scans itself; the test, by hand
// through Render::scans; or a thread of the platform's own.
enum class Scans { kNone, kByHand, kThread };

class TestPlatform : public jet2::gxm::RenderPlatform {
public:
    TestPlatform(Render& render, jet2gxm::test::FakeMemory& memory, Scans scans = Scans::kNone)
        : render_(render), memory_(memory), scans_(scans) {}
    jet2gxm::MemoryDevice& memory() override { return memory_; }
    std::unique_ptr<jet2::gxm::WakeSignal> make_wake_signal(const char*) override {
        return std::make_unique<jet2::gxm::CvWakeSignal>();
    }
    bool start(const jet2::gxm::RenderThreadSetup& setup) override {
        render_.progress = &setup.progress;
        render_.vertex_job_us = setup.vertex_job_us;
        render_.worker = &setup.worker;
        render_.staging = &setup.staging;
        render_.bank = &setup.bank;
        render_.width = setup.width;
        render_.height = setup.height;
        sink_ = std::make_unique<CopyingSink>(render_);
        player_ = std::make_unique<jet2::gxm::Player>(setup.ring, *sink_);
        thread_ = std::thread([this] { player_->run(); });
        return true;
    }
    void join() override {
        if (thread_.joinable()) thread_.join();
    }
    bool start_scan_thread(jet2::gxm::ScanQueue& queue) override {
        if (scans_ == Scans::kNone) return false;
        render_.scans = &queue;
        if (scans_ == Scans::kThread) scan_thread_ = std::thread([&queue] { queue.run(); });
        return true;
    }
    bool start_encode_thread(void (*main)(void*), void* argument) override {
        encode_thread_ = std::thread(main, argument);
        return true;
    }
    void join_encode_thread() override {
        if (encode_thread_.joinable()) encode_thread_.join();
    }
    void join_scan_thread() override {
        if (scan_thread_.joinable()) scan_thread_.join();
    }

private:
    Render& render_;
    jet2gxm::test::FakeMemory& memory_;
    Scans scans_;
    std::thread scan_thread_, encode_thread_;
    std::unique_ptr<CopyingSink> sink_;
    std::unique_ptr<jet2::gxm::Player> player_;
    std::thread thread_;
};

// ---- the bank ---------------------------------------------------------------------------------------------------

// The sources the tests' programs are compiled from, in the bank's eyes.
constexpr const char* kVertexSource = "float4 main(float4 p : ATTR0) : SV_Position { return p; }";
constexpr const char* kPixelSource = "Texture2D t; float4 main() : SV_Target { return 1; }";
constexpr const char* kCubeSource = "TextureCube c; float4 main() : SV_Target { return 1; }";
constexpr const char* kPlainSource = "float4 main() : SV_Target { return 1; }";

inline bank_image::Program program(const char* source, uint8_t stage, uint8_t variant, uint16_t buffer_bytes,
                                   uint8_t samplers, uint8_t cubes) {
    bank_image::Program p;
    p.hash = jet2::gxm::fnv1a64(source);
    p.stage = stage;
    p.variant = variant;
    p.mask = stage == 0 ? 1 : 0;
    p.buffer_bytes = buffer_bytes;
    p.samplers = samplers;
    p.cubes = cubes;
    if (stage == 0) p.attributes = {0};
    return p;
}

// A vertex program that hands ATTR9 through as texture coordinate set 0, and a pixel program whose alpha is unit 0's
// texture at that set, tested against a reference (the forms region.h and alpha.h read off the translator's HLSL).
constexpr const char* kCoordinateSource =
    "V2P main(VIn i) {\n\tfloat4 v9 = i.a9;\n\t{\n\t\tfloat4 t = v9;\n\t\tt.w = 1;\n\t\to.t0 = t;\n\t}\n}\n";
constexpr const char* kCutoutSource =
    "float4 main(V2P i) : SV_Target {\n"
    "\tfloat4 t0 = float4(1, 1, 1, 1);\n"
    "\tt0 = Fetch0((i.t0).xy * textureScale[0].xy);\n"
    "\tfloat4 current = v0, temporary = 0;\n"
    "\t{\n\t\tfloat4 alpha = t0;\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n"
    "\tfloat4 result = current;\n"
    "\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n\t\tif (!(a > r)) discard;\n\t}\n"
    "\treturn result;\n}\n";
// A vertex program whose diffuse colour is ATTR3 (the fixed function's shadow volumes) and one that takes its alpha from
// the material, and pixel programs tested a > r whose alpha is the vertex colour's, the texture factor's, or unit 0's
// texture times the vertex colour.
constexpr const char* kColourSource = "V2P main(VIn i) {\n\tfloat4 v3 = i.a3;\n\to.d0 = v3;\n}\n";
constexpr const char* kMaterialSource =
    "V2P main(VIn i) {\n\tfloat4 md = materialDiffuse;\n\to.d0 = saturate(float4(diffuse, md.a));\n}\n";
#define JET2_TEST_ALPHA_TEST \
    "\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n\t\tif (!(a > r)) discard;\n\t}\n" \
    "\treturn result;\n}\n"
constexpr const char* kShadowSource =
    "float4 main(V2P i) : SV_Target {\n\tfloat4 current = v0, temporary = 0;\n\tfloat4 result = current;\n"
    JET2_TEST_ALPHA_TEST;
constexpr const char* kFactorSource =
    "float4 main(V2P i) : SV_Target {\n\tfloat4 current = v0, temporary = 0;\n"
    "\t{\n\t\tfloat4 alpha = textureFactor;\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n"
    "\tfloat4 result = current;\n" JET2_TEST_ALPHA_TEST;
constexpr const char* kTexturedShadowSource =
    "float4 main(V2P i) : SV_Target {\n\tfloat4 t0 = float4(1, 1, 1, 1);\n\tt0 = Fetch0((i.t0).xy);\n"
    "\tfloat4 current = v0, temporary = 0;\n"
    "\t{\n\t\tfloat4 alpha = t0 * v0;\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n"
    "\tfloat4 result = current;\n" JET2_TEST_ALPHA_TEST;
#undef JET2_TEST_ALPHA_TEST
// A game program with a palette, as ProgramVertexSource writes one: the blend index v2.x times c[96].x is the address,
// and it reads c[100 + a0]. Its fixed rows are screen (0), depthRange (2), reverse (3) and c[96] (116); c[] starts at
// row 20.
constexpr const char* kRowsSource =
    "cbuffer VSC : register(b0) {\n\tfloat4 screen;\n\tfloat4 screenView;\n\tfloat4 depthRange;\n\tfloat4 reverse;\n"
    "\tfloat4 defaults[16];\n\tfloat4 c[192];\n};\n"
    "float4 Constant(int index) { return (index < 0 || index > 191) ? float4(0,0,0,0) : c[index]; }\n"
    "V2P main(VIn i) {\n\tfloat4 v0 = i.a0;\n\tfloat4 v2 = i.a2;\n\tfloat4 r2 = float4(0,0,0,0);\n"
    "\tfloat4 r12 = float4(0,0,0,0);\n\tint a0 = 0;\n"
    "\t{\n\t\tfloat4 A = (v2.xyzw), B = (c[96].xxxx), C = (v2.xyzw);\n\t\tfloat4 M = Mul(A, B);\n\t\tr2.x = M.x;\n\t}\n"
    "\t{\n\t\tfloat4 A = (r2.xyzw), B = (float4(0,0,0,0).xyzw), C = (float4(0,0,0,0).xyzw);\n"
    "\t\tfloat4 M = A;\n\t\ta0 = (int)floor(A.x + 0.001);\n\t}\n"
    "\t{\n\t\tfloat4 A = (v0.xyzw), B = (Constant(100 + a0).xyzw), C = (v0.xyzw);\n"
    "\t\tfloat4 M = dot(A, B).xxxx;\n\t\tr12.x = M.x;\n\t}\n"
    "\tV2P o;\n\to.position = r12 * screen + depthRange + reverse.z;\n\treturn o;\n}\n";
// The fixed function pipeline's position, in the shape position_form.h reads.
constexpr const char* kLinearSource =
    "cbuffer VSC : register(b0) {\n\tfloat4 screen;\n\tfloat4 screenView;\n\tfloat4 depthRange;\n\tfloat4 reverse;\n"
    "\tfloat4 defaults[16];\n\trow_major float4x4 worldViewProjection;\n};\n"
    "V2P main(VIn i) {\n\tfloat4 v0 = i.a0;\n\tfloat4 position = float4(v0.xyz, 1);\n"
    "\tfloat4 clip = mul(position, worldViewProjection);\n"
    "\tfloat sx = clip.x * screenView.z * 0.5 + clip.w * (screenView.x + screenView.z * 0.5);\n"
    "\tfloat sy = -clip.y * screenView.w * 0.5 + clip.w * (screenView.y + screenView.w * 0.5);\n"
    "\tfloat cx = sx * screen.x - clip.w;\n\tfloat cy = clip.w - sy * screen.y;\n\tfloat z = clip.z;\n"
    "\to.pos = float4(cx * screen.z + screen.w * clip.w, cy, z, clip.w);\n}\n";
// A vertex program of `attributes` with a uniform buffer of `buffer_bytes`.
inline bank_image::Program vertex_program(const char* source, std::vector<uint8_t> attributes, uint16_t buffer_bytes) {
    bank_image::Program p = program(source, 0, 0, buffer_bytes, 0, 0);
    p.mask = 0;
    for (const uint8_t n : attributes) p.mask = static_cast<uint16_t>(p.mask | 1u << n);
    p.attributes = std::move(attributes);
    return p;
}
// A pixel program with the alpha test (variant 0) or without (variant 3).
inline bank_image::Program tested_program(const char* source, uint8_t variant, uint8_t samplers) {
    bank_image::Program p = program(source, 1, variant, 528, samplers, 0);
    p.flags = variant == 0 ? jet2::gxm::kProgramDiscards : 0;
    return p;
}
inline bank_image::Program coordinate_program() {
    bank_image::Program p = program(kCoordinateSource, 0, 0, 400, 0, 0);
    p.mask = 1 | 1u << 9;
    p.attributes = {0, 9};
    return p;
}
// `variant` 0: with the alpha test; 3 (ShaderVariant::kNoTest): without.
inline bank_image::Program cutout_program(uint8_t variant, uint8_t flags) {
    bank_image::Program p = program(kCutoutSource, 1, variant, 528, 1, 0);
    p.flags = flags;
    return p;
}

inline std::string write_bank(const char* path) {
    bank_image::Image image({
        program(kVertexSource, 0, 0, 400, 0, 0),
        program(kPixelSource, 1, 0, 528, 1, 0),   // samples unit 0
        program(kPixelSource, 1, 1, 528, 1, 0),   // and without the blur taps
        program(kPixelSource, 1, 5, 528, 1, 0),   // and without the texture scale
        program(kCubeSource, 1, 0, 0, 2, 2),      // samples unit 1 as a cube, reads no uniform
        program(kPlainSource, 1, 0, 0, 0, 0),
        coordinate_program(),
        cutout_program(0, jet2::gxm::kProgramDiscards),
        cutout_program(3, 0),
        vertex_program(kColourSource, {0, 3}, 400),
        vertex_program(kColourSource, {0, 3, 9}, 400),
        vertex_program(kMaterialSource, {0}, 848),
        vertex_program(kRowsSource, {0, 2}, 212 * 16),
        tested_program(kShadowSource, 0, 0),
        tested_program(kShadowSource, 3, 0),
        tested_program(kFactorSource, 0, 0),
        tested_program(kFactorSource, 3, 0),
        tested_program(kTexturedShadowSource, 0, 1),
        tested_program(kTexturedShadowSource, 3, 1),
        vertex_program(kLinearSource, {0}, 384),
    });
    std::FILE* file = std::fopen(path, "wb");
    std::fwrite(image.data(), 1, image.size(), file);
    std::fclose(file);
    return path;
}

// JET2_REFERENCE_BANK's: the full program of kPixelSource differs (its tag), the rest are the same bytes.
inline std::string write_reference_bank(const char* path) {
    bank_image::Program changed = program(kPixelSource, 1, 0, 528, 1, 0);
    changed.tag = 1;
    bank_image::Image image({
        program(kVertexSource, 0, 0, 400, 0, 0),
        changed,
        program(kPixelSource, 1, 1, 528, 1, 0),
        program(kCubeSource, 1, 0, 0, 2, 2),
        program(kPlainSource, 1, 0, 0, 0, 0),
    });
    std::FILE* file = std::fopen(path, "wb");
    std::fwrite(image.data(), 1, image.size(), file);
    std::fclose(file);
    return path;
}

inline std::vector<std::string>& log_lines() {
    static std::vector<std::string> lines;
    return lines;
}
inline void keep_log(const char* line) { log_lines().push_back(line); }

// A device over the harness. `folder` receives the bank and the miss file.
struct Harness {
    explicit Harness(uint32_t slot_bytes = 1u << 20, const std::string& folder = JET2_TEST_FOLDER,
                     const std::string& reference = std::string(), Scans scans = Scans::kNone,
                     uint64_t scan_limit_bytes = 8u << 20, bool census = false) {
        jet2::gxm::GxmOptions options;
        options.bank_path = write_bank((folder + "/test.jet2gxm").c_str());
        options.reference_bank_path = reference;
        options.miss_path = folder + "/misses.txt";
        std::remove(options.miss_path.c_str());
        miss_path = options.miss_path;
        options.slot_bytes = slot_bytes;
        options.log = keep_log;
        options.stats_interval_ns = 0;
        options.scan_limit_bytes = scan_limit_bytes;
        options.census = census;
        log_lines().clear();
        device = jet2::gxm::make_gxm_device(std::make_unique<TestPlatform>(render, memory, scans), options, 960, 544);
    }
    // Everything recorded has been played.
    void drain() { device->drain(); }
    // With Scans::kByHand: runs every waiting scan. Their results reach the objects at the next frame().
    uint32_t scan() {
        uint32_t run = 0;
        while (render.scans && render.scans->run_one()) ++run;
        return run;
    }
    // Ends and presents one frame.
    void frame(gpu::Texture* back = nullptr) {
        device->EndFrame(back, 960, 544);
        device->Present();
    }

    Render render;
    jet2gxm::test::FakeMemory memory;
    std::string miss_path;
    std::unique_ptr<GxmDevice> device;
};

inline gpu::TextureDesc target_desc(uint32_t width, uint32_t height, gpu::Format format) {
    gpu::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.target = true;
    return desc;
}

}  // namespace device_test
