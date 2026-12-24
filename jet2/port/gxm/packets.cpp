#include "packets.h"

#include <cassert>
#include <cstdio>
#include <cstring>

#include "../profile/ab_switch.h"

namespace jet2::gxm {

namespace {

enum class PacketType : uint16_t {
    Draw = 1,   // 0 is the ring's padding
    Texture,
    Geometry,
    Shader,
    ReleaseTexture,
    ReleaseGeometry,
    TextureScanned,
    Scanned,
    ClearColour,
    ClearDepth,
    Copy,
    Read,
    EndFrame,
    Present,
    SetVSync,
    Flush,
    Drain,
    Shutdown,
};

// What follows a draw's head, in this order.
enum DrawParts : uint16_t {
    kPackTargets = 1,
    kPackView = 2,
    kPackState = 4,       // state (but its topology), blend factor, stencil reference
    kPackBlock = 8,       // the vertex constants are the marked block's
    kPackRows = 16,       // rows of it, as runs
    kPackWhole = 32,      // or a whole vertex block of another kind
    kPackPixel = 64,
    kPackVertices = 128,  // a draw with vertices of its own (they, then the indices)
    kPackStaged = 256,    // those in a staging block
    kPackCheck = 512,     // the draw whole, to compare
    kPackHasVertices = 1024,   // of kPackVertices: the draw has vertices, and indices
    kPackHasIndices = 2048,
};

struct DrawHead {
    uint16_t parts;
    uint8_t texture_mask, sampler_mask;
    uint8_t topology, stencil_ref;
    uint16_t stride;
    uint32_t vertex_count, index_count;
    uint32_t vertex_generation, pixel_generation;
    uint32_t vertex_bytes, pixel_bytes;   // 0: none
};

struct ViewPart {
    float viewport[4];
    RECT scissor;
};

struct StatePart {
    gpu::State state;
    float blend_factor[4];
    uint32_t stencil_ref;
};

struct ReadRequest {
    gpu::Texture* texture;
    std::vector<uint8_t>* pixels;
    UINT width, height;
    bool ok;
};

constexpr uint32_t padded(uint32_t bytes) { return (bytes + 3) & ~3u; }

// The lines of a draw's packet are asked for at once, not one after another as the player walks it: the device thread's
// core wrote them last. Only the packet being played.
jet2::ab::Switch ask_packet("JET2_M49_PACKET_ASK");

void ask_for(const RecordHeader& packet) {
    constexpr uint32_t kMost = 768, kLine = 32;   // most draws' packets; a Cortex-A9 line
    const auto* const at = reinterpret_cast<const uint8_t*>(&packet);
    const uint32_t bytes = packet.size < kMost ? packet.size : kMost;
    for (uint32_t offset = kLine; offset < bytes; offset += kLine) __builtin_prefetch(at + offset);
}

// A packet's bytes, written front to back; every part begins on a word.
struct Out {
    uint8_t* at;
    void bytes(const void* from, uint32_t size) {
        std::memcpy(at, from, size);
        at += padded(size);
    }
    template <class Value>
    void value(const Value& v) {
        bytes(&v, sizeof v);
    }
};

struct In {
    const uint8_t* at;
    const uint8_t* bytes(uint32_t size) {
        const uint8_t* const from = at;
        at += padded(size);
        return from;
    }
    template <class Value>
    Value value() {
        Value v;
        std::memcpy(&v, bytes(sizeof v), sizeof v);
        return v;
    }
};

// A packet of `payload` bytes reserved, its header written; the caller fills the payload and commits.
Out reserve(Ring& ring, PacketType type, uint32_t payload) {
    const uint32_t size = sizeof(RecordHeader) + padded(payload);
    auto* at = static_cast<uint8_t*>(ring.reserve(size));
    const RecordHeader header{static_cast<uint16_t>(type), static_cast<uint16_t>(size)};
    std::memcpy(at, &header, sizeof header);
    return Out{at + sizeof header};
}

void empty_packet(Ring& ring, PacketType type) {
    reserve(ring, type, 0);
    ring.commit();
}

// One value after another, as one packet.
template <class... Values>
void packet(Ring& ring, PacketType type, const Values&... values) {
    Out out = reserve(ring, type, (0u + ... + padded(sizeof values)));
    (out.value(values), ...);
    ring.commit();
}

// The device thread's: what device.cpp says of its block of vertex constants (packets.h).
struct ConstantMarks {
    static constexpr uint32_t kRows = 256, kCompared = 4;
    const uint8_t* block = nullptr;
    uint32_t rows = 0;
    uint32_t dirty[kRows / 32] = {};
    uint32_t compared[kCompared] = {}, compared_count = 0;

    void mark(uint32_t first, uint32_t count) {
        if (first >= rows) return;
        if (count > rows - first) count = rows - first;
        for (uint32_t row = first; row < first + count;) {
            const uint32_t word = row / 32, bit = row % 32;
            const uint32_t here = 32 - bit < first + count - row ? 32 - bit : first + count - row;
            dirty[word] |= (here == 32 ? ~0u : (1u << here) - 1) << bit;
            row += here;
        }
    }
};

ConstantMarks g_marks;

}  // namespace

}  // namespace jet2::gxm

extern "C" void jet2_gxm_constant_block(const void* block, unsigned bytes, const unsigned* compared, unsigned count) {
    jet2::gxm::ConstantMarks& marks = jet2::gxm::g_marks;
    marks = jet2::gxm::ConstantMarks();
    assert(bytes % 16 == 0 && bytes / 16 <= marks.kRows && count <= marks.kCompared);
    marks.block = static_cast<const uint8_t*>(block);
    marks.rows = bytes / 16;
    for (unsigned i = 0; i < count; i++) marks.compared[i] = compared[i];
    marks.compared_count = count;
}

extern "C" void jet2_gxm_constant_rows(unsigned first, unsigned count) { jet2::gxm::g_marks.mark(first, count); }

namespace jet2::gxm {

PacketWriter::PacketWriter(Ring& ring, Staging& staging, bool check)
    : ring_(ring), staging_(staging), check_(check) {
    g_marks = ConstantMarks();
}

uint32_t PacketWriter::block_runs(const uint8_t* block) {
    ConstantMarks& marks = g_marks;
    if (!block_sent_) {
        marks.mark(0, marks.rows);
        for (uint32_t i = 0; i < marks.compared_count; i++)
            std::memcpy(shadow_[i], block + 16 * marks.compared[i], 16);
        block_sent_ = true;
    } else {
        for (uint32_t i = 0; i < marks.compared_count; i++) {
            const uint32_t row = marks.compared[i];
            if (std::memcmp(shadow_[i], block + 16 * row, 16) != 0) {
                std::memcpy(shadow_[i], block + 16 * row, 16);
                marks.mark(row, 1);
            }
        }
    }
    runs_.clear();
    uint32_t rows = 0;
    for (uint32_t word = 0; word < ConstantMarks::kRows / 32; word++) {
        uint32_t bits = marks.dirty[word];
        marks.dirty[word] = 0;
        while (bits != 0) {
            const uint32_t first = static_cast<uint32_t>(__builtin_ctz(bits));
            const uint32_t after = ~(bits >> first);   // the run ends at the first clear bit
            const uint32_t count = after == 0 ? 32 - first : static_cast<uint32_t>(__builtin_ctz(after));
            bits &= count + first >= 32 ? 0u : ~0u << (first + count);
            const uint32_t at = word * 32 + first;
            rows += count;
            if (!runs_.empty() && runs_.back().first + runs_.back().count == at)
                runs_.back().count = static_cast<uint16_t>(runs_.back().count + count);
            else
                runs_.push_back(Run{static_cast<uint16_t>(at), static_cast<uint16_t>(count)});
        }
    }
    return rows;
}

void PacketWriter::draw(const gpu::Draw& d) {
    DrawHead head{};
    uint32_t parts = 0;
    uint32_t bytes = sizeof(DrawHead) + 3 * sizeof(void*);

    if (!targets_sent_ || d.colour != colour_ || d.depth != depth_) {
        parts |= kPackTargets;
        targets_sent_ = true;
        colour_ = d.colour;
        depth_ = d.depth;
        bytes += 2 * sizeof(void*);
    }
    uint32_t view_generation = 0, state_generation = 0, sampler_generation[4] = {};
#ifdef JET2_GPU_PART_GENERATIONS
    view_generation = d.viewGeneration;
    state_generation = d.stateGeneration;
    for (int i = 0; i < 4; i++) sampler_generation[i] = d.samplerGeneration[i];
#endif
    if (view_generation == 0 || view_generation != view_generation_) {
        parts |= kPackView;
        view_generation_ = view_generation;
        bytes += sizeof(ViewPart);
    }
    if (state_generation == 0 || state_generation != state_generation_) {
        parts |= kPackState;
        state_generation_ = state_generation;
        bytes += padded(sizeof(StatePart));
    }
    uint32_t mask = 0, samplers = 0;
    for (uint32_t i = 0; i < 4; i++) {
        if (!d.textures[i]) continue;
        mask |= 1u << i;
        bytes += sizeof(void*);
        if (sampler_generation[i] == 0 || sampler_generation[i] != sampler_generation_[i]) {
            samplers |= 1u << i;
            sampler_generation_[i] = sampler_generation[i];
            bytes += padded(sizeof(gpu::Sampler));
        }
    }

    uint32_t vertex_generation = 0, pixel_generation = 0;
#ifdef JET2_GPU_CONSTANT_GENERATIONS
    vertex_generation = d.vertexConstantsGeneration;
    pixel_generation = d.pixelConstantsGeneration;
#endif
    const auto* vertex = static_cast<const uint8_t*>(d.vertexConstants);
    const uint32_t vertex_bytes = vertex ? d.vertexConstantBytes : 0;
    const uint32_t pixel_bytes = d.pixelConstants ? d.pixelConstantBytes : 0;
    assert(vertex_bytes <= 0xFFFF && pixel_bytes <= 0xFFFF);
    runs_.clear();
    if (vertex_bytes != 0 && vertex == g_marks.block && vertex_bytes <= g_marks.rows * 16) {
        parts |= kPackBlock;
        const uint32_t rows = block_runs(vertex);
        if (rows != 0) {
            parts |= kPackRows;
            bytes += static_cast<uint32_t>((runs_.size() + 1) * sizeof(Run)) + rows * 16;
        }
    } else if (vertex_bytes != 0 && (vertex_generation == 0 || vertex_generation != other_generation_ ||
                                     d.vertexConstants != other_at_ || vertex_bytes != other_bytes_)) {
        parts |= kPackWhole;
        other_generation_ = vertex_generation;
        other_at_ = d.vertexConstants;
        other_bytes_ = vertex_bytes;
        bytes += padded(vertex_bytes);
    }
    if (pixel_bytes != 0 && (pixel_generation == 0 || pixel_generation != pixel_generation_ ||
                             d.pixelConstants != pixel_at_ || pixel_bytes != pixel_bytes_)) {
        parts |= kPackPixel;
        pixel_generation_ = pixel_generation;
        pixel_at_ = d.pixelConstants;
        pixel_bytes_ = pixel_bytes;
        bytes += padded(pixel_bytes);
    }

    uint32_t vertices_bytes = 0, indices_bytes = 0;
    uint8_t* staged = nullptr;
    if (!d.geometry) {
        parts |= kPackVertices;
        if (d.vertices) parts |= kPackHasVertices;
        if (d.indices) parts |= kPackHasIndices;
        vertices_bytes = d.vertices ? d.vertexCount * d.stride : 0;
        indices_bytes = d.indices ? d.indexCount * 4 : 0;
        if (vertices_bytes + indices_bytes > kInlineStreamBytes) {
            staged = static_cast<uint8_t*>(staging_.allocate(vertices_bytes + indices_bytes));
            if (!staged) {
                dropped_draws_++;
                // what was marked as sent was not: send it again
                targets_sent_ = false;
                view_generation_ = state_generation_ = other_generation_ = pixel_generation_ = 0;
                for (uint32_t& generation : sampler_generation_) generation = 0;
                other_at_ = pixel_at_ = nullptr;
                block_sent_ = false;
                return;
            }
            parts |= kPackStaged;
            if (vertices_bytes) std::memcpy(staged, d.vertices, vertices_bytes);
            if (indices_bytes) std::memcpy(staged + vertices_bytes, d.indices, indices_bytes);
            bytes += sizeof(void*);
        } else {
            bytes += padded(vertices_bytes) + padded(indices_bytes);
        }
    }
    if (check_) {
        parts |= kPackCheck;
        bytes += padded(sizeof(gpu::Draw)) + padded(vertex_bytes) + padded(pixel_bytes);
    }

    head.parts = static_cast<uint16_t>(parts);
    head.texture_mask = static_cast<uint8_t>(mask);
    head.sampler_mask = static_cast<uint8_t>(samplers);
    head.topology = static_cast<uint8_t>(d.state.topology);
    head.stencil_ref = d.stencilRef;
    head.stride = static_cast<uint16_t>(d.stride);
    head.vertex_count = d.vertexCount;
    head.index_count = d.indexCount;
    head.vertex_generation = vertex_generation;
    head.pixel_generation = pixel_generation;
    head.vertex_bytes = vertex_bytes;
    head.pixel_bytes = pixel_bytes;

    Out out = reserve(ring_, PacketType::Draw, bytes);
    out.value(head);
    out.value(d.vertexShader);
    out.value(d.pixelShader);
    out.value(d.geometry);
    if (parts & kPackTargets) {
        out.value(d.colour);
        out.value(d.depth);
    }
    if (parts & kPackView) {
        ViewPart view;
        std::memcpy(view.viewport, d.viewport, sizeof view.viewport);
        view.scissor = d.scissor;
        out.value(view);
    }
    if (parts & kPackState) {
        StatePart state;
        state.state = d.state;
        std::memcpy(state.blend_factor, d.blendFactor, sizeof state.blend_factor);
        state.stencil_ref = d.stencilRef;
        out.value(state);
    }
    for (uint32_t i = 0; i < 4; i++)
        if (mask >> i & 1) out.value(d.textures[i]);
    for (uint32_t i = 0; i < 4; i++)
        if (samplers >> i & 1) out.value(d.samplers[i]);
    if (parts & kPackRows) {
        for (const Run& run : runs_) {
            out.value(run);
            out.bytes(vertex + 16u * run.first, 16u * run.count);
        }
        out.value(Run{0, 0});
    }
    if (parts & kPackWhole) out.bytes(vertex, vertex_bytes);
    if (parts & kPackPixel) out.bytes(d.pixelConstants, pixel_bytes);
    if (parts & kPackStaged) out.value(staged);
    else if (parts & kPackVertices) {
        if (vertices_bytes) out.bytes(d.vertices, vertices_bytes);
        if (indices_bytes) out.bytes(d.indices, indices_bytes);
    }
    if (parts & kPackCheck) {
        out.value(d);
        if (vertex_bytes) out.bytes(vertex, vertex_bytes);
        if (pixel_bytes) out.bytes(d.pixelConstants, pixel_bytes);
    }
    ring_.commit();
    draw_packet_bytes_ += sizeof(RecordHeader) + padded(bytes);
}

void PacketWriter::texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* staged) {
    packet(ring_, PacketType::Texture, texture, desc, staged);
    ring_.wake();   // the staging block is released only by the render thread
}

void PacketWriter::geometry(gpu::Geometry* geometry, void* staged, UINT stride, UINT vertex_count, UINT index_count) {
    packet(ring_, PacketType::Geometry, geometry, staged, stride, vertex_count, index_count);
    ring_.wake();
}

void PacketWriter::shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) {
    packet(ring_, PacketType::Shader, shader, stage, attributes);
}

void PacketWriter::release(gpu::Texture* texture) { packet(ring_, PacketType::ReleaseTexture, texture); }

void PacketWriter::release(gpu::Geometry* geometry) { packet(ring_, PacketType::ReleaseGeometry, geometry); }

void PacketWriter::texture_scanned(gpu::Texture* texture, const TextureFacts& facts) {
    packet(ring_, PacketType::TextureScanned, texture, facts);
}

void PacketWriter::scanned(ScanResult* result) { packet(ring_, PacketType::Scanned, result); }

void PacketWriter::clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) {
    if (rects != nullptr && count == 0) return;
    const bool all = rects == nullptr;
    if (all) count = 0;
    do {
        const UINT part = count < kMaxClearRects ? count : kMaxClearRects;
        Out out = reserve(ring_, PacketType::ClearColour,
                          sizeof target + 4 * sizeof(float) + 2 * sizeof(uint32_t) + part * sizeof(RECT));
        out.value(target);
        out.bytes(rgba, 4 * sizeof(float));
        out.value(static_cast<uint32_t>(all));
        out.value(static_cast<uint32_t>(part));
        if (part) out.bytes(rects, part * sizeof(RECT));
        ring_.commit();
        rects += part;
        count -= part;
    } while (count != 0);
}

void PacketWriter::clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) {
    packet(ring_, PacketType::ClearDepth, target, static_cast<uint32_t>(depth), static_cast<uint32_t>(stencil), z,
           static_cast<uint32_t>(s));
}

void PacketWriter::copy(gpu::Texture* to, gpu::Texture* from) { packet(ring_, PacketType::Copy, to, from); }

bool PacketWriter::read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) {
    ReadRequest request{texture, &pixels, 0, 0, false};
    packet(ring_, PacketType::Read, &request);
    ring_.drain();   // the encode thread has written the request's answer
    width = request.width;
    height = request.height;
    return request.ok;
}

void PacketWriter::end_frame(gpu::Texture* back, UINT width, UINT height, uint32_t cells_meshes,
                             uint32_t cells_bytes) {
    packet(ring_, PacketType::EndFrame, back, width, height, cells_meshes, cells_bytes);
    ring_.wake();   // the rest of the frame goes to the GPU now, not when the next group is full
}

// Waits until the encode thread has ended the frame, which waits for the render thread to have finished the one before:
// one frame ahead of the render thread, as without the encode thread. The packets of the frame are nearly all played by
// then, since it plays them as they come.
void PacketWriter::present() {
    empty_packet(ring_, PacketType::Present);
    ring_.drain();
}

void PacketWriter::set_vsync(bool on) { packet(ring_, PacketType::SetVSync, static_cast<uint32_t>(on)); }

void PacketWriter::flush() {
    empty_packet(ring_, PacketType::Flush);
    ring_.wake();
}

void PacketWriter::settle() { ring_.drain(); }

void PacketWriter::drain() {
    empty_packet(ring_, PacketType::Drain);
    ring_.drain();
}

void PacketWriter::shutdown() {
    empty_packet(ring_, PacketType::Shutdown);
    ring_.drain();
}

// ---- the encode thread --------------------------------------------------------------------------------------------

void PacketPlayer::draw(const uint8_t* at) {
    In in{at};
    const DrawHead head = in.value<DrawHead>();
    const uint32_t parts = head.parts;
    draw_.vertexShader = in.value<gpu::Shader*>();
    draw_.pixelShader = in.value<gpu::Shader*>();
    draw_.geometry = in.value<gpu::Geometry*>();
    if (parts & kPackTargets) {
        draw_.colour = in.value<gpu::Texture*>();
        draw_.depth = in.value<gpu::Texture*>();
    }
    if (parts & kPackView) {
        const ViewPart view = in.value<ViewPart>();
        std::memcpy(draw_.viewport, view.viewport, sizeof draw_.viewport);
        draw_.scissor = view.scissor;
#ifdef JET2_GPU_PART_GENERATIONS
        draw_.viewGeneration = ++part_generation_;
#endif
    }
    if (parts & kPackState) {
        const StatePart state = in.value<StatePart>();
        draw_.state = state.state;
        std::memcpy(draw_.blendFactor, state.blend_factor, sizeof draw_.blendFactor);
#ifdef JET2_GPU_PART_GENERATIONS
        draw_.stateGeneration = ++part_generation_;
#endif
    }
    draw_.state.topology = static_cast<decltype(draw_.state.topology)>(head.topology);
    draw_.stencilRef = head.stencil_ref;
    for (uint32_t i = 0; i < 4; i++)
        draw_.textures[i] = head.texture_mask >> i & 1 ? in.value<gpu::Texture*>() : nullptr;
    for (uint32_t i = 0; i < 4; i++) {
        if (!(head.sampler_mask >> i & 1)) continue;
        draw_.samplers[i] = in.value<gpu::Sampler>();
#ifdef JET2_GPU_PART_GENERATIONS
        draw_.samplerGeneration[i] = ++part_generation_;
#endif
    }

    if (parts & kPackRows) {
        struct Run {
            uint16_t first, count;
        };
        for (Run run = in.value<Run>(); run.count != 0; run = in.value<Run>()) {
            const size_t end = 16u * (run.first + run.count);
            if (block_.size() < end) block_.resize(end);
            std::memcpy(block_.data() + 16u * run.first, in.bytes(16u * run.count), 16u * run.count);
        }
    }
    if (parts & kPackWhole) {
        const uint8_t* const from = in.bytes(head.vertex_bytes);
        other_.assign(from, from + head.vertex_bytes);
    }
    if (parts & kPackPixel) {
        const uint8_t* const from = in.bytes(head.pixel_bytes);
        pixel_.assign(from, from + head.pixel_bytes);
    }
    std::vector<uint8_t>& constants = parts & kPackBlock ? block_ : other_;
    if (constants.size() < head.vertex_bytes) constants.resize(head.vertex_bytes);
    draw_.vertexConstants = head.vertex_bytes ? constants.data() : nullptr;
    draw_.vertexConstantBytes = head.vertex_bytes;
    draw_.pixelConstants = head.pixel_bytes ? pixel_.data() : nullptr;
    draw_.pixelConstantBytes = head.pixel_bytes;
#ifdef JET2_GPU_CONSTANT_GENERATIONS
    draw_.vertexConstantsGeneration = head.vertex_generation;
    draw_.pixelConstantsGeneration = head.pixel_generation;
#endif
    draw_.stride = head.stride;
    draw_.vertexCount = head.vertex_count;
    draw_.indexCount = head.index_count;
    draw_.vertices = nullptr;
    draw_.indices = nullptr;
    uint8_t* staged = nullptr;
    if (parts & kPackVertices) {
        const uint32_t vertices_bytes = parts & kPackHasVertices ? head.vertex_count * head.stride : 0;
        const uint32_t indices_bytes = parts & kPackHasIndices ? head.index_count * 4 : 0;
        const uint8_t* vertices;
        const uint8_t* indices;
        if (parts & kPackStaged) {
            staged = in.value<uint8_t*>();
            vertices = staged;
            indices = staged + vertices_bytes;
        } else {
            vertices = in.bytes(vertices_bytes);
            indices = in.bytes(indices_bytes);
        }
        if (parts & kPackHasVertices) draw_.vertices = reinterpret_cast<const float*>(vertices);
        if (parts & kPackHasIndices) draw_.indices = reinterpret_cast<const uint32_t*>(indices);
    }
    if (parts & kPackCheck) compare(in.at);
    backend_.draw(draw_);
    if (staged) staging_.release(staged);
}

// JET2_GXM_ENCODE=check: the draw as the writer had it against the one the changes made. A difference is a write that
// was not told (device/device_patches.py, packets.h).
void PacketPlayer::compare(const uint8_t* at) {
    In in{at};
    const gpu::Draw whole = in.value<gpu::Draw>();
    const char* field = nullptr;
    if (whole.colour != draw_.colour || whole.depth != draw_.depth) field = "targets";
    for (uint32_t i = 0; i < 4 && !field; i++) {
        if (whole.textures[i] != draw_.textures[i]) field = "textures";
        else if (draw_.textures[i] && std::memcmp(&whole.samplers[i], &draw_.samplers[i], sizeof(gpu::Sampler)) != 0)
            field = "sampler";
    }
    if (!field && (std::memcmp(whole.viewport, draw_.viewport, sizeof draw_.viewport) != 0 ||
                   std::memcmp(&whole.scissor, &draw_.scissor, sizeof draw_.scissor) != 0))
        field = "view";
    if (!field && (std::memcmp(&whole.state, &draw_.state, sizeof draw_.state) != 0 ||
                   std::memcmp(whole.blendFactor, draw_.blendFactor, sizeof draw_.blendFactor) != 0 ||
                   whole.stencilRef != draw_.stencilRef))
        field = "state";
    const uint8_t* const vertex = in.bytes(draw_.vertexConstantBytes);
    if (!field && draw_.vertexConstantBytes &&
        std::memcmp(vertex, draw_.vertexConstants, draw_.vertexConstantBytes) != 0)
        field = "vertex constants";
    const uint8_t* const pixel = in.bytes(draw_.pixelConstantBytes);
    if (!field && draw_.pixelConstantBytes &&
        std::memcmp(pixel, draw_.pixelConstants, draw_.pixelConstantBytes) != 0)
        field = "pixel constants";
    if (!field) return;
    const uint32_t count = differing_.load(std::memory_order_relaxed) + 1;
    differing_.store(count, std::memory_order_relaxed);
    if (count <= 8 && log_) {
        char line[96];
        std::snprintf(line, sizeof line, "gxm: encode check differs: %s (%u so far)", field,
                      static_cast<unsigned>(count));
        log_(line);
    }
}

void PacketPlayer::play(const RecordHeader& packet) {
    const auto* const at = reinterpret_cast<const uint8_t*>(&packet) + sizeof(RecordHeader);
    In in{at};
    switch (static_cast<PacketType>(packet.type)) {
    case PacketType::Draw:
        if (ask_packet.on()) ask_for(packet);
        draw(at);
        break;
    case PacketType::Texture: {
        auto* const texture = in.value<gpu::Texture*>();
        const auto desc = in.value<gpu::TextureDesc>();
        backend_.texture(texture, desc, in.value<void*>());
        break;
    }
    case PacketType::Geometry: {
        auto* const geometry = in.value<gpu::Geometry*>();
        auto* const staged = in.value<void*>();
        const auto stride = in.value<UINT>();
        const auto vertex_count = in.value<UINT>();
        backend_.geometry(geometry, staged, stride, vertex_count, in.value<UINT>());
        break;
    }
    case PacketType::Shader: {
        auto* const shader = in.value<gpu::Shader*>();
        const auto stage = in.value<gpu::Stage>();
        backend_.shader(shader, stage, in.value<uint16_t>());
        break;
    }
    case PacketType::ReleaseTexture:
        backend_.release(in.value<gpu::Texture*>());
        break;
    case PacketType::ReleaseGeometry:
        backend_.release(in.value<gpu::Geometry*>());
        break;
    case PacketType::TextureScanned: {
        auto* const texture = in.value<gpu::Texture*>();
        backend_.texture_scanned(texture, in.value<TextureFacts>());
        break;
    }
    case PacketType::Scanned:
        backend_.scanned(in.value<ScanResult*>());
        break;
    case PacketType::ClearColour: {
        auto* const target = in.value<gpu::Texture*>();
        float rgba[4];
        std::memcpy(rgba, in.bytes(sizeof rgba), sizeof rgba);
        const bool all = in.value<uint32_t>() != 0;
        const auto count = in.value<uint32_t>();
        const RECT* rects = all ? nullptr : reinterpret_cast<const RECT*>(in.bytes(count * sizeof(RECT)));
        backend_.clear_colour(target, rgba, rects, count);
        break;
    }
    case PacketType::ClearDepth: {
        auto* const target = in.value<gpu::Texture*>();
        const bool depth = in.value<uint32_t>() != 0;
        const bool stencil = in.value<uint32_t>() != 0;
        const float z = in.value<float>();
        backend_.clear_depth(target, depth, stencil, z, static_cast<uint8_t>(in.value<uint32_t>()));
        break;
    }
    case PacketType::Copy: {
        auto* const to = in.value<gpu::Texture*>();
        backend_.copy(to, in.value<gpu::Texture*>());
        break;
    }
    case PacketType::Read: {
        auto* const request = in.value<ReadRequest*>();
        request->ok = backend_.read(request->texture, *request->pixels, request->width, request->height);
        break;
    }
    case PacketType::EndFrame: {
        auto* const back = in.value<gpu::Texture*>();
        const auto width = in.value<UINT>();
        const auto height = in.value<UINT>();
        const auto meshes = in.value<uint32_t>();
        backend_.end_frame(back, width, height, meshes, in.value<uint32_t>());
        break;
    }
    case PacketType::Present:
        backend_.present();
        break;
    case PacketType::SetVSync:
        backend_.set_vsync(in.value<uint32_t>() != 0);
        break;
    case PacketType::Flush:
        backend_.flush();
        break;
    case PacketType::Drain:
        backend_.drain();
        break;
    case PacketType::Shutdown:
        backend_.shutdown();
        break;
    }
}

void PacketPlayer::run(Ring& ring, const std::atomic<bool>& stop) {
    for (;;) {
        while (const RecordHeader* next = ring.front()) {
            play(*next);
            ring.pop();
        }
        if (stop.load(std::memory_order_seq_cst)) return;
        backend_.flush();   // the render thread has everything recorded before this thread sleeps
        ring.sleep(&stop);
    }
}

}  // namespace jet2::gxm

