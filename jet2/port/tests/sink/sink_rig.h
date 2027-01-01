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
#include "msaa.h"
#include "render_loop.h"
#include "ring.h"
#include "wake.h"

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

// The device's three frame slots over host memory, named slot0 to slot2.
struct Slots {
    static constexpr uint32_t kBytes = 64u << 10;
    Slots() : memory(jet2gxm::FrameSlots::kSlots * kBytes / 16), slots(base(), kBytes) {
        for (uint32_t i = 0; i < jet2gxm::FrameSlots::kSlots; ++i)
            fake_gxm::name_region(base() + i * kBytes, kBytes, "slot" + std::to_string(i));
    }
    uint8_t* base() { return reinterpret_cast<uint8_t*>(memory.data()); }
    struct alignas(16) Vector {
        uint8_t bytes[16];
    };
    std::vector<Vector> memory;
    jet2gxm::FrameSlots slots;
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

// Programs are their names: "v<tag>/<stride>/<index width>" and "f<tag>[:m<mask>][:2x]".
class Patcher : public PatcherBackend {
public:
    bool register_program(const void* gxp, uint32_t, uintptr_t* id) override {
        *id = static_cast<const uint8_t*>(gxp)[0x20];
        return true;
    }
    std::vector<VertexPatch> vertex_patches;
    void* create_vertex_program(uintptr_t id, const VertexPatch& patch) override {
        vertex_patches.push_back(patch);
        return keep("v" + std::to_string(id) + "/" + std::to_string(patch.stride) + (patch.index32 ? "/u32" : "/u16"));
    }
    void* create_fragment_program(uintptr_t id, const FragmentPatch& patch) override {
        return keep("f" + std::to_string(id) + (patch.blended ? ":m" + std::to_string(patch.color_mask) : "") +
                    (patch.multisampled ? ":2x" : ""));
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

// The device's storage: the arenas and the stores that allocate the textures, targets and kept geometry.
struct Storage {
    explicit Storage(jet2gxm::MemoryDevice& memory)
        : texture_arena(memory, jet2gxm::texture_arena_spec()), geometry_arena(memory, jet2gxm::geometry_arena_spec()),
          target_arena(memory, jet2gxm::target_arena_spec()), textures(texture_arena), geometry(geometry_arena),
          targets(target_arena) {
        std::string err;
        REQUIRE_MESSAGE((texture_arena.init(err) && geometry_arena.init(err) && target_arena.init(err)), err);
    }
    jet2gxm::GpuArena texture_arena, geometry_arena, target_arena;
    jet2gxm::TextureStore textures;
    jet2gxm::GeometryStore geometry;
    jet2gxm::TargetPool targets;
};

// The resource worker, synchronous; with `defer` it leaves the flag unset until the render thread waits for it, as a
// worker on another CPU may.
class Worker : public ResourceWorker {
public:
    void convert_texture(gpu::Texture& texture, void* data, jet2::gxm::Staging& staging) override {
        if (!defer) return inline_.convert_texture(texture, data, staging);
        if (data != nullptr) staging.release(data);
    }
    void write_geometry(gpu::Geometry& geometry, void* block, jet2::gxm::Staging& staging) override {
        inline_.write_geometry(geometry, block, staging);
    }
    void wait(const std::atomic<bool>& done) override {
        ++waits;
        const_cast<std::atomic<bool>&>(done).store(true);
    }
    bool defer = false;
    int waits = 0;

private:
    InlineResourceWorker inline_;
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
// The same pixel program without its blur taps.
inline bank_image::Program game_pixel_noblur() {
    bank_image::Program program = game_pixel();
    program.variant = 1;
    program.tag = 102;
    return program;
}
// And that one without the texture scale.
inline bank_image::Program game_pixel_noscale() {
    bank_image::Program program = game_pixel();
    program.variant = 5;
    program.tag = 103;
    return program;
}

// A pixel program that discards, and its variant without the alpha test.
inline bank_image::Program game_pixel_cut() {
    bank_image::Program program = game_pixel();
    program.hash = fnv1a64("ps_cut");
    program.flags = kProgramDiscards;
    program.tag = 105;
    return program;
}
inline bank_image::Program game_pixel_cut_notest() {
    bank_image::Program program = game_pixel_cut();
    program.variant = 3;
    program.flags = 0;
    program.tag = 106;
    return program;
}

// The game's programs. With `trimmed_vertex`, the pixel programs read the outputs word 0x605 and the bank holds the
// vertex program written for it (tag 104).
inline std::vector<bank_image::Program> game_programs(bool trimmed_vertex) {
    std::vector<bank_image::Program> programs{game_vertex(), game_pixel(), game_pixel_noblur(), game_pixel_noscale()};
    if (trimmed_vertex) {
        for (size_t i = 1; i < programs.size(); ++i) programs[i].outputs = 0x605;
        bank_image::Program trimmed = game_vertex();
        trimmed.variant = 7;
        trimmed.outputs = 0x605;
        trimmed.tag = 104;
        programs.push_back(trimmed);
    }
    return programs;
}

struct Rig {
    // With `reference_programs`, the cache also reads a reference bank of them (JET2_REFERENCE_BANK). `with_census`:
    // JET2_GXM_CENSUS=5. `with_changes`: JET2_GXM_CHANGES=1.
    explicit Rig(std::vector<bank_image::Program> reference_programs = {}, bool trimmed_vertex = false,
                 bool with_census = true, bool with_changes = false)
        : image(prepare(game_programs(trimmed_vertex))), storage(memory),
          ring_memory(16384),
          ring(ring_memory.data(), 65536, consumer_wake, producer_wake), progress(gpu_wake),
          recorder(ring, slots.slots, staging, progress) {
        REQUIRE(bank.open(image->data(), image->size()));
        if (!reference_programs.empty()) {
            reference_image = std::make_unique<bank_image::Image>(std::move(reference_programs));
            REQUIRE(reference_bank.open(reference_image->data(), reference_image->size()));
        }
        cache = std::make_unique<ProgramCache>(bank, patcher, reference_image ? &reference_bank : nullptr, &log);
        SinkConfig config;
        config.context = fake_gxm::context();
        config.render_targets = &render_targets;
        for (int i = 0; i < 3; ++i) {
            display_surfaces[i].words[0] = 100 + i;
            fake_gxm::name_region(display_pixels[i].data(), display_pixels[i].size(), "display" + std::to_string(i));
            config.display[i] = {&display_surfaces[i], fake_gxm::sync_object(i), display_pixels[i].data()};
        }
        config.notification_words = words;
        config.census_seconds = with_census ? 5 : 0;
        config.changes = with_changes;
        config.log = [](void* lines, const char* line) {
            static_cast<std::vector<std::string>*>(lines)->emplace_back(line);
        };
        config.log_context = &sink_lines;
        sink = std::make_unique<GxmSink>(config, SinkServices{memory, staging, worker, bank, *cache, progress});
        std::string err;
        // As the device does before any target exists (gpu_gxm.cpp).
        if (jet2gxm::msaa_possible()) storage.targets.allow_multisampled_depth();
        REQUIRE_MESSAGE(sink->init(err), err);
        player = std::make_unique<Player>(ring, *sink);
        create_game_shaders();
    }

    static std::unique_ptr<bank_image::Image> prepare(std::vector<bank_image::Program> programs) {
        fake_gxm::reset();
        programs.push_back(game_pixel_cut());
        programs.push_back(game_pixel_cut_notest());
        return std::make_unique<bank_image::Image>(std::move(programs));
    }

    void play() {
        ring.wake();
        while (player->step()) {
        }
    }

    // As the device makes them: the bank's program and what its variants read (gpu_gxm.cpp CreateShader).
    void create_shader(gpu::Shader& shader, gpu::Stage stage, const char* source, uint16_t mask) {
        shader.ref = resolve_shader(bank, log, stage, source, mask);
        shader.reference = shader.ref;
        if (reference_image) {
            bool covered;
            shader.reference = resolve_reference(bank, reference_bank, shader.ref, &covered);
        }
        for (const int32_t entry : {shader.ref.full, shader.ref.noblur, shader.ref.noblur_noscale}) {
            if (entry < 0) continue;
            const BankProgram program = bank.at(static_cast<uint32_t>(entry));
            if (program.buffer_bytes > shader.buffer_bytes) shader.buffer_bytes = program.buffer_bytes;
            shader.samplers |= program.samplers;
            shader.cubes |= program.cubes;
        }
        recorder.create_shader(&shader, stage, mask);
    }
    void create_game_shaders() {
        create_shader(vertex_shader, gpu::STAGE_VERTEX, "vs_game", 1 | 1u << 3);
        create_shader(pixel_shader, gpu::STAGE_PIXEL, "ps_game", 0);
        create_shader(cut_shader, gpu::STAGE_PIXEL, "ps_cut", 0);   // its alpha test discards
        play();
    }
    void create_target(gpu::Texture& texture, uint32_t width, uint32_t height, gpu::Format format = gpu::FORMAT_BGRA8) {
        texture.desc.width = width;
        texture.desc.height = height;
        texture.desc.format = format;
        texture.desc.target = true;
        std::string err;
        texture.target = storage.targets.create(texture.desc, err);
        REQUIRE_MESSAGE(texture.target != nullptr, err);
        CHECK(recorder.create_texture(&texture, texture.desc, nullptr));
        play();
    }
    // A sampled 2D BGRA8 texture of one level.
    void create_texture(gpu::Texture& texture, uint32_t width, uint32_t height) {
        texture.desc.width = width;
        texture.desc.height = height;
        std::string err;
        texture.stored = storage.textures.create(texture.desc, err);
        REQUIRE_MESSAGE(texture.stored != nullptr, err);
        std::vector<uint32_t> pixels(width * height, 0xFF00FF00);
        const gpu::SubData data{pixels.data(), width * 4, width * height * 4};
        CHECK(recorder.create_texture(&texture, texture.desc, &data));
        play();
    }
    void create_geometry(gpu::Geometry& geometry, const float* values, uint32_t vertex_count, const uint32_t* list,
                         uint32_t index_count) {
        std::string err;
        geometry.keep(storage.geometry.reserve(32, vertex_count, index_count, err));
        REQUIRE_MESSAGE(geometry.kept != nullptr, err);
        CHECK(recorder.create_geometry(&geometry, values, 32, vertex_count, list, index_count));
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
    // With what the device adds to a draw (gpu_gxm.cpp Submit).
    void submit(const gpu::Draw& d, bool without_blur = false, bool blend_off = false, bool without_scale = false) {
        DrawInfo info(d);
        info.vertex_buffer_bytes = d.vertexShader->buffer_bytes;
        info.pixel_buffer_bytes = d.pixelShader->buffer_bytes;
        info.without_blur = without_blur;
        info.without_scale = without_scale;
        info.blend_off = blend_off;
        info.blend_off_by_region = blend_off_by_region;
        info.alpha = alpha;
        info.runs = runs;
        info.vertex_generation = info.pixel_generation = generation;
        CHECK(recorder.submit(d, info));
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
    // The pointer a log line's "gxm-sink+<n>" or "slot0+<n>" names.
    const uint8_t* sink_pointer(const std::string& line) {
        const size_t at = line.find("gxm-sink+");
        if (at != std::string::npos) return memory.bases.at("gxm-sink") + std::stoul(line.substr(at + 9));
        const size_t slot = line.find("slot0+");
        REQUIRE(slot != std::string::npos);
        return slots.base() + std::stoul(line.substr(slot + 6));
    }

    std::unique_ptr<bank_image::Image> image;   // first: resets the fake before anything is named
    std::vector<std::string> sink_lines;        // what the sink logged; before the sink, which keeps a pointer to it
    NamedMemory memory;
    Storage storage;
    std::vector<uint32_t> ring_memory;
    Slots slots;
    Staging staging;
    Worker worker;
    Bank bank;
    std::unique_ptr<bank_image::Image> reference_image;
    Bank reference_bank;
    Patcher patcher;
    std::unique_ptr<ProgramCache> cache;
    struct NoMisses : MissWriter {
        bool append(const void*, size_t) override { return true; }
    } misses;
    LookupLog log{&misses};
    volatile uint32_t words[GxmSink::kNotificationWords] = {};
    RenderTargets render_targets{};
    ColourSurface display_surfaces[3]{};
    // Whole 960x544 buffers: the sink reads a picture it has drawn straight into one.
    std::vector<uint8_t> display_pixels[3] = {std::vector<uint8_t>(960 * 544 * 4), std::vector<uint8_t>(960 * 544 * 4),
                                              std::vector<uint8_t>(960 * 544 * 4)};
    std::unique_ptr<GxmSink> sink;
    CvWakeSignal consumer_wake, producer_wake, gpu_wake;
    Ring ring;
    GpuProgress progress;
    Recorder recorder;
    std::unique_ptr<Player> player;

    gpu::Shader vertex_shader, pixel_shader, cut_shader;
    uint8_t alpha = 0;   // jet2::gxm::AlphaDecision of the next submit
    const jet2::gxm::RunList* runs = nullptr;       // of the next submit (run_pass.h)
    bool blend_off_by_region = false;   // and whether only the region it reads turned its blending off
    uint32_t generation = 0;   // of the constants (encode.h DrawInfo); 0: unknown, so each draw brings new blocks
    float vertex_constants[16] = {1, 2, 3, 4};
    float pixel_constants[12] = {5, 6, 7, 8};
    float vertices[24] = {};
    uint32_t indices[3] = {0, 1, 2};
};

}  // namespace sink_test
