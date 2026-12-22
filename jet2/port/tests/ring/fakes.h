// Stand-ins for what surrounds the ring: the frame slots and staging memory of the device, and a Sink that keeps a
// deep copy of everything it is given, as its pointers live only during the call.
#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "decode.h"
#include "encode.h"
#include "frame_memory.h"
#include "ring.h"
#include "texture_data.h"
#include "wake.h"

// The backend's objects, which gpu.h only declares. The ring passes them through by address.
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

namespace ring_test {

// Three slots of host memory, as the GPU-mapped frame slots are.
class FakeSlots : public jet2::gxm::FrameSlots {
public:
    explicit FakeSlots(uint32_t slot_bytes) : slot_bytes_(slot_bytes) {
        for (auto& slot : slots_) slot.resize(slot_bytes / 4 + 4);
    }
    void begin(uint32_t frame) override {
        begun.push_back(frame);
        current_ = frame % 3;
        used_ = 0;
    }
    void* allocate(uint32_t bytes, uint32_t alignment) override {
        auto* base = reinterpret_cast<uint8_t*>(slots_[current_].data());
        const uintptr_t at = (reinterpret_cast<uintptr_t>(base) + used_ + alignment - 1) / alignment * alignment;
        const uint32_t offset = static_cast<uint32_t>(at - reinterpret_cast<uintptr_t>(base));
        if (offset + bytes > slot_bytes_) return nullptr;
        used_ = offset + bytes;
        allocations++;
        std::memset(base + offset, 0xCD, bytes);  // so that bytes left unwritten show
        return base + offset;
    }
    uint32_t used() const { return used_; }
    std::vector<uint32_t> begun;
    uint32_t allocations = 0;

private:
    const uint32_t slot_bytes_;
    std::vector<uint32_t> slots_[3];
    uint32_t current_ = 0, used_ = 0;
};

class FakeStaging : public jet2::gxm::Staging {
public:
    void* allocate(uint32_t bytes) override {
        if (fail) return nullptr;
        auto block = std::make_unique<std::vector<uint32_t>>(bytes / 4 + 1);
        void* data = block->data();
        std::lock_guard<std::mutex> lock(mutex_);
        blocks_[data] = std::move(block);
        return data;
    }
    void release(void* block) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (blocks_.erase(block) != 1) bad_releases++;
    }
    size_t live() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return blocks_.size();
    }
    bool fail = false;
    int bad_releases = 0;

private:
    mutable std::mutex mutex_;
    std::map<void*, std::unique_ptr<std::vector<uint32_t>>> blocks_;
};

inline std::vector<uint8_t> bytes_of(const void* data, size_t bytes) {
    const auto* begin = static_cast<const uint8_t*>(data);
    return data ? std::vector<uint8_t>(begin, begin + bytes) : std::vector<uint8_t>();
}

struct CapturedDraw {
    gpu::Texture* colour;
    gpu::Texture* depth;
    gpu::Texture* textures[4];
    bool has_sampler[4];
    gpu::Sampler samplers[4];
    gpu::Shader* vertex_shader;
    gpu::Shader* pixel_shader;
    gpu::Geometry* geometry;
    const void* vertices_at;
    std::vector<uint8_t> vertices;
    uint32_t stride, vertex_count, index_count;
    bool index32;
    const void* indices_at;
    std::vector<uint32_t> indices;  // widened
    const void* vertex_constants_at;
    std::vector<uint8_t> vertex_constants;
    const void* pixel_constants_at;
    std::vector<uint8_t> pixel_constants;
    float viewport[4];
    RECT scissor;
    gpu::State state;
    float blend_factor[4];
    uint8_t stencil_ref;
};

// One call of the Sink, other than a draw.
struct Call {
    std::string op;
    gpu::Texture* texture = nullptr;
    gpu::Texture* source = nullptr;
    gpu::Shader* shader = nullptr;
    gpu::Geometry* geometry = nullptr;
    gpu::TextureDesc desc;
    std::vector<uint8_t> data;
    std::vector<uint32_t> indices;
    std::vector<RECT> rects;
    float colour[4] = {};
    float z = 0;
    bool all = false, depth = false, stencil = false, on = false;
    uint32_t stencil_value = 0, width = 0, height = 0, frame = 0, stride = 0, vertex_count = 0;
    int stage = -1;
    uint16_t attributes = 0;
};

class RecordingSink : public jet2::gxm::Sink {
public:
    explicit RecordingSink(jet2::gxm::Staging& staging) : staging_(staging) {}

    void create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* data) override {
        Call& call = add("create_texture");
        call.texture = texture;
        call.desc = desc;
        if (data) {
            call.data = bytes_of(data, jet2::gxm::texture_data_bytes(desc));
            staging_.release(data);
        }
    }
    void release_texture(gpu::Texture* texture) override { add("release_texture").texture = texture; }
    void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, uint32_t count) override {
        Call& call = add("clear_colour");
        call.texture = target;
        std::memcpy(call.colour, rgba, 16);
        call.all = rects == nullptr;
        if (rects) call.rects.assign(rects, rects + count);
    }
    void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override {
        Call& call = add("clear_depth");
        call.texture = target;
        call.depth = depth;
        call.stencil = stencil;
        call.z = z;
        call.stencil_value = s;
    }
    void copy(gpu::Texture* to, gpu::Texture* from) override {
        Call& call = add("copy");
        call.texture = to;
        call.source = from;
    }
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) override {
        add("read").texture = texture;
        if (!read_succeeds) return false;
        width = 3;
        height = 2;
        pixels.assign(3 * 2 * 4, 0x5A);
        return true;
    }
    void create_shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) override {
        Call& call = add("create_shader");
        call.shader = shader;
        call.stage = stage;
        call.attributes = attributes;
    }
    void release_shader(gpu::Shader* shader) override { add("release_shader").shader = shader; }
    void create_geometry(gpu::Geometry* geometry, const float* vertices, uint32_t stride, uint32_t vertex_count,
                         const uint32_t* indices, uint32_t index_count, void* block) override {
        Call& call = add("create_geometry");
        call.geometry = geometry;
        call.stride = stride;
        call.vertex_count = vertex_count;
        call.data = bytes_of(vertices, static_cast<size_t>(stride) * vertex_count);
        call.indices.assign(indices, indices + index_count);
        staging_.release(block);
    }
    void release_geometry(gpu::Geometry* geometry) override { add("release_geometry").geometry = geometry; }
    void draw(const jet2::gxm::SinkDraw& d) override {
        CapturedDraw c{};
        c.colour = d.colour;
        c.depth = d.depth;
        for (int i = 0; i < 4; i++) {
            c.textures[i] = d.textures[i];
            c.has_sampler[i] = d.samplers[i] != nullptr;
            if (d.samplers[i]) c.samplers[i] = *d.samplers[i];
        }
        c.vertex_shader = d.vertex_shader;
        c.pixel_shader = d.pixel_shader;
        c.geometry = d.geometry;
        c.vertices_at = d.vertices;
        c.vertices = bytes_of(d.vertices, static_cast<size_t>(d.stride) * d.vertex_count);
        c.stride = d.stride;
        c.vertex_count = d.vertex_count;
        c.index_count = d.index_count;
        c.index32 = d.index32;
        c.indices_at = d.indices;
        for (uint32_t i = 0; d.indices && i < d.index_count; i++)
            c.indices.push_back(d.index32 ? static_cast<const uint32_t*>(d.indices)[i]
                                          : static_cast<const uint16_t*>(d.indices)[i]);
        c.vertex_constants_at = d.vertex_constants;
        c.vertex_constants = bytes_of(d.vertex_constants, d.vertex_constant_bytes);
        c.pixel_constants_at = d.pixel_constants;
        c.pixel_constants = bytes_of(d.pixel_constants, d.pixel_constant_bytes);
        std::memcpy(c.viewport, d.viewport, 16);
        c.scissor = *d.scissor;
        c.state = *d.state;
        std::memcpy(c.blend_factor, d.blend_factor, 16);
        c.stencil_ref = d.stencil_ref;
        if (keep_draws) draws.push_back(std::move(c));
        if (on_draw) on_draw(keep_draws ? draws.back() : c);
        if (keep_draws) add("draw");
    }
    void end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) override {
        Call& call = add("end_frame");
        call.texture = back;
        call.width = width;
        call.height = height;
        call.frame = frame;
    }
    void present(uint32_t frame) override { add("present").frame = frame; }
    void set_vsync(bool on) override { add("set_vsync").on = on; }
    void shutdown() override { add("shutdown"); }

    std::vector<std::string> ops() const {
        std::vector<std::string> names;
        for (const Call& call : calls) names.push_back(call.op);
        return names;
    }

    std::vector<Call> calls;
    std::vector<CapturedDraw> draws;
    bool keep_draws = true;
    bool read_succeeds = true;
    std::function<void(const CapturedDraw&)> on_draw;

private:
    Call& add(const char* op) {
        calls.emplace_back();
        calls.back().op = op;
        return calls.back();
    }
    jet2::gxm::Staging& staging_;
};

// The whole path, Recorder to Sink, over a ring large enough that a single thread can write and then play.
struct Path {
    explicit Path(uint32_t ring_bytes = 1u << 16, uint32_t slot_bytes = 1u << 20)
        : memory(ring_bytes / 4),
          ring(memory.data(), ring_bytes, consumer, producer),
          slots(slot_bytes),
          sink(staging),
          recorder(ring, slots, staging),
          player(ring, sink) {}

    void play() {
        while (player.step()) {
        }
    }

    std::vector<uint32_t> memory;
    jet2::gxm::CvWakeSignal consumer, producer;
    jet2::gxm::Ring ring;
    FakeSlots slots;
    FakeStaging staging;
    RecordingSink sink;
    jet2::gxm::Recorder recorder;
    jet2::gxm::Player player;
};

}  // namespace ring_test
