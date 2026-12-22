// The sink as the render thread runs it: a real Recorder writes records into a real ring, a real Player plays them into
// a GxmSink, and libgxm is the recording fake. The bank holds two "game" programs and the fallbacks.
#pragma once

#include <doctest.h>

#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bank_image.h"
#include "encode.h"
#include "fake_gxm.h"
#include "fake_memory.h"
#include "gxm_sink.h"
#include "ring.h"
#include "wake.h"

// The producer's objects, which gpu.h only declares.
namespace gpu {
struct Texture {
    int id;
};
struct Shader {
    int id;
};
struct Geometry {
    int id;
};
}  // namespace gpu

namespace sink_test {

using namespace jet2::gxm;

// Device memory whose blocks the fake libgxm can name.
class NamedMemory : public jet2gxm::test::FakeMemory {
public:
    bool map_block(const char* name, jet2gxm::MemoryKind kind, jet2gxm::MemoryAccess access, uint32_t bytes,
                   jet2gxm::MemoryBlock& out, std::string& err) override {
        if (!FakeMemory::map_block(name, kind, access, bytes, out, err)) return false;
        fake_gxm::name_region(out.base, bytes, name);
        bases[name] = out.base;
        return true;
    }
    std::map<std::string, uint8_t*> bases;
};

// Three frame slots of host memory, named slot0 to slot2.
class Slots : public jet2::gxm::FrameSlots {
public:
    static constexpr uint32_t kBytes = 64u << 10;
    Slots() {
        for (int i = 0; i < 3; ++i) {
            memory_[i].resize(kBytes / 16);
            fake_gxm::name_region(memory_[i].data(), kBytes, "slot" + std::to_string(i));
        }
    }
    void begin(uint32_t frame) override {
        current_ = frame % 3;
        used_ = 0;
    }
    void* allocate(uint32_t bytes, uint32_t alignment) override {
        const uint32_t at = (used_ + alignment - 1) / alignment * alignment;
        if (at + bytes > kBytes) return nullptr;
        used_ = at + bytes;
        return reinterpret_cast<uint8_t*>(memory_[current_].data()) + at;
    }

private:
    struct alignas(16) Vector {
        uint8_t bytes[16];
    };
    std::vector<Vector> memory_[3];
    uint32_t current_ = 0, used_ = 0;
};

class Staging : public jet2::gxm::Staging {
public:
    void* allocate(uint32_t bytes) override {
        auto block = std::make_unique<std::vector<uint32_t>>(bytes / 4 + 1);
        void* data = block->data();
        blocks_[data] = std::move(block);
        return data;
    }
    void release(void* block) override { CHECK(blocks_.erase(block) == 1); }
    size_t live() const { return blocks_.size(); }

private:
    std::map<void*, std::unique_ptr<std::vector<uint32_t>>> blocks_;
};

// Programs are their names: "v<tag>/<stride>/<index width>" and "f<tag>[:m<mask>]".
class Patcher : public PatcherBackend {
public:
    bool register_program(const void* gxp, uint32_t, uintptr_t* id) override {
        *id = static_cast<const uint8_t*>(gxp)[0x20];
        return true;
    }
    void* create_vertex_program(uintptr_t id, const VertexPatch& patch) override {
        return keep("v" + std::to_string(id) + "/" + std::to_string(patch.stride) + (patch.index32 ? "/u32" : "/u16"));
    }
    void* create_fragment_program(uintptr_t id, const FragmentPatch& patch) override {
        return keep("f" + std::to_string(id) + (patch.blended ? ":m" + std::to_string(patch.color_mask) : ""));
    }
    void release_vertex_program(void*) override {}
    void release_fragment_program(void*) override {}
    void unregister_program(uintptr_t) override {}

private:
    void* keep(const std::string& name) {
        names_.push_back(std::make_unique<std::string>(name));
        return &(*names_.back())[0];
    }
    std::vector<std::unique_ptr<std::string>> names_;
};

struct Shaders : ShaderRefs {
    std::map<const gpu::Shader*, ShaderRef> refs;
    const ShaderRef* ref_of(const gpu::Shader* shader) const override {
        auto found = refs.find(shader);
        return found == refs.end() ? nullptr : &found->second;
    }
};

inline bank_image::Program game_vertex() {
    bank_image::Program program;
    program.hash = fnv1a64("vs_game");
    program.mask = 1 | 1u << 3;   // position and colour
    program.buffer_bytes = 64;
    program.attributes = {0, 3};
    program.tag = 100;
    return program;
}
inline bank_image::Program game_pixel() {
    bank_image::Program program;
    program.hash = fnv1a64("ps_game");
    program.stage = 1;
    program.buffer_bytes = 48;
    program.samplers = 1;
    program.tag = 101;
    return program;
}

struct Rig {
    Rig()
        : image(prepare({game_vertex(), game_pixel()})), ring_memory(16384), slots(), staging(),
          ring(ring_memory.data(), 65536, consumer_wake, producer_wake), recorder(ring, slots, staging) {
        REQUIRE(bank.open(image->data(), image->size()));
        cache = std::make_unique<ProgramCache>(bank, patcher);
        SinkConfig config;
        config.context = fake_gxm::context();
        config.render_targets = &render_targets;
        for (int i = 0; i < 3; ++i) {
            display_surfaces[i].words[0] = 100 + i;
            fake_gxm::name_region(display_pixels[i], sizeof display_pixels[i], "display" + std::to_string(i));
            config.display[i] = {&display_surfaces[i], fake_gxm::sync_object(i), display_pixels[i]};
        }
        config.notification_words = words;
        config.idle_us = [](void* context) { return *static_cast<uint64_t*>(context); };
        config.idle_context = &idle_us;
        sink = std::make_unique<GxmSink>(
            config, SinkServices{memory, staging, bank, *cache, shaders, completed_serial});
        std::string err;
        REQUIRE_MESSAGE(sink->init(err), err);
        player = std::make_unique<Player>(ring, *sink);
        create_game_shaders();
    }

    static std::unique_ptr<bank_image::Image> prepare(std::vector<bank_image::Program> programs) {
        fake_gxm::reset();
        return std::make_unique<bank_image::Image>(std::move(programs));
    }

    void play() {
        ring.wake();
        while (player->step()) {
        }
    }

    void create_shader(gpu::Shader& shader, gpu::Stage stage, const char* source, uint16_t mask) {
        shaders.refs[&shader] = resolve_shader(bank, log, stage, source, mask);
        recorder.create_shader(&shader, stage, mask);
    }
    void create_game_shaders() {
        create_shader(vertex_shader, gpu::STAGE_VERTEX, "vs_game", 1 | 1u << 3);
        create_shader(pixel_shader, gpu::STAGE_PIXEL, "ps_game", 0);
        play();
    }
    void create_target(gpu::Texture& texture, uint32_t width, uint32_t height, gpu::Format format = gpu::FORMAT_BGRA8) {
        gpu::TextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.format = format;
        desc.target = true;
        CHECK(recorder.create_texture(&texture, desc, nullptr));
        play();
    }
    // A sampled 2D BGRA8 texture of one level.
    void create_texture(gpu::Texture& texture, uint32_t width, uint32_t height) {
        gpu::TextureDesc desc;
        desc.width = width;
        desc.height = height;
        std::vector<uint32_t> pixels(width * height, 0xFF00FF00);
        const gpu::SubData data{pixels.data(), width * 4, width * height * 4};
        CHECK(recorder.create_texture(&texture, desc, &data));
        play();
    }

    // A triangle of the game's programs: 3 vertices of 32 bytes, 3 indices, 64 and 48 bytes of constants.
    gpu::Draw draw(gpu::Texture* colour, gpu::Texture* depth) {
        gpu::Draw d{};
        d.colour = colour;
        d.depth = depth;
        d.viewport[2] = 640;
        d.viewport[3] = 480;
        d.scissor = RECT{0, 0, 4096, 4096};
        d.vertexShader = &vertex_shader;
        d.pixelShader = &pixel_shader;
        d.state.writeMask = 15;
        d.state.depthEnable = d.state.depthWrite = 1;
        d.state.depthFunc = 6;
        d.state.cull = gpu::CULL_BACK;
        d.state.topology = gpu::TOPOLOGY_TRIANGLES;
        d.vertexConstants = vertex_constants;
        d.vertexConstantBytes = sizeof vertex_constants;
        d.pixelConstants = pixel_constants;
        d.pixelConstantBytes = sizeof pixel_constants;
        d.vertices = vertices;
        d.stride = 32;
        d.vertexCount = 3;
        d.indices = indices;
        d.indexCount = 3;
        return d;
    }
    void submit(const gpu::Draw& d) {
        CHECK(recorder.submit(d));
        play();
    }
    void end_frame(gpu::Texture& back, uint32_t width, uint32_t height) {
        recorder.end_frame(&back, width, height);
        recorder.present();
        play();
    }
    void clear_colour(gpu::Texture& target) {
        const float blue[4] = {0, 0, 1, 1};
        recorder.clear_colour(&target, blue, nullptr, 0);
        play();
    }
    void clear_depth(gpu::Texture& target, float z = 0) {
        recorder.clear_depth(&target, true, true, z, 0);
        play();
    }

    // The log with every address of the sink's own memory as "sink".
    static std::vector<std::string> normalized() {
        std::vector<std::string> out;
        for (std::string line : fake_gxm::log()) {
            for (size_t at = line.find("gxm-sink+"); at != std::string::npos; at = line.find("gxm-sink+", at)) {
                size_t end = at + 9;
                while (end < line.size() && line[end] >= '0' && line[end] <= '9') ++end;
                line.replace(at, end - at, "sink");
            }
            out.push_back(line);
        }
        return out;
    }
    // The pointer a log line's "gxm-sink+<n>" names.
    uint8_t* sink_pointer(const std::string& line) const {
        const size_t at = line.find("gxm-sink+");
        REQUIRE(at != std::string::npos);
        return memory.bases.at("gxm-sink") + std::stoul(line.substr(at + 9));
    }

    std::unique_ptr<bank_image::Image> image;   // first: resets the fake before anything is named
    NamedMemory memory;
    std::vector<uint32_t> ring_memory;
    Slots slots;
    Staging staging;
    Bank bank;
    Patcher patcher;
    std::unique_ptr<ProgramCache> cache;
    Shaders shaders;
    struct NoMisses : MissWriter {
        bool append(const void*, size_t) override { return true; }
    } misses;
    LookupLog log{&misses};
    std::atomic<uint32_t> completed_serial{0xFFFFFFFF};
    uint64_t idle_us = 0;
    volatile uint32_t words[GxmSink::kNotificationWords] = {};
    RenderTargets render_targets{};
    ColourSurface display_surfaces[3]{};
    uint8_t display_pixels[3][64] = {};
    std::unique_ptr<GxmSink> sink;
    CvWakeSignal consumer_wake, producer_wake;
    Ring ring;
    Recorder recorder;
    std::unique_ptr<Player> player;

    gpu::Shader vertex_shader{1}, pixel_shader{2};
    float vertex_constants[16] = {1, 2, 3, 4};
    float pixel_constants[12] = {5, 6, 7, 8};
    float vertices[24] = {};
    uint32_t indices[3] = {0, 1, 2};
};

}  // namespace sink_test
