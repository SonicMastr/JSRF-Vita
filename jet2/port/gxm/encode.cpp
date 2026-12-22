#include "encode.h"

#include <cassert>
#include <cstring>
#include <new>

#include "texture_data.h"

namespace jet2::gxm {

namespace {

// Uniform buffers need 4 bytes; 16 keeps a block's float4s on their own vector boundary. (64 is only for buffers the
// GPU writes: SDK reference, Graphics Internals Guide 4.10.) One alignment for a draw's whole block.
constexpr uint32_t kBlockAlignment = 16;

constexpr uint32_t aligned(uint32_t bytes) { return (bytes + kBlockAlignment - 1) & ~(kBlockAlignment - 1); }

uint32_t word_at(const uint8_t* at) {
    uint32_t word;
    std::memcpy(&word, at, 4);
    return word;
}

// Whether two blocks hold the same bytes. Not memcmp: VitaSDK's (newlib) takes eleven instructions a word, and goes
// byte by byte when either block is unaligned, which for a few KiB of unchanged constants costs more than copying
// them again. This takes about one instruction a byte: the differences of eight words are OR-ed, then tested once.
bool same_bytes(const uint8_t* a, const uint8_t* b, uint32_t bytes) {
    uint32_t i = 0;
    for (; i + 32 <= bytes; i += 32) {
        const uint32_t difference =
            (word_at(a + i) ^ word_at(b + i)) | (word_at(a + i + 4) ^ word_at(b + i + 4)) |
            (word_at(a + i + 8) ^ word_at(b + i + 8)) | (word_at(a + i + 12) ^ word_at(b + i + 12)) |
            (word_at(a + i + 16) ^ word_at(b + i + 16)) | (word_at(a + i + 20) ^ word_at(b + i + 20)) |
            (word_at(a + i + 24) ^ word_at(b + i + 24)) | (word_at(a + i + 28) ^ word_at(b + i + 28));
        if (difference != 0) return false;
    }
    for (; i < bytes; i++)
        if (a[i] != b[i]) return false;
    return true;
}

// 32-bit indices narrowed to 16, two to a store: the slot is uncached memory, where whole words go out fastest.
void write_indices16(uint8_t* to, const uint32_t* from, uint32_t count) {
    uint32_t i = 0;
    for (; i + 1 < count; i += 2) {
        const uint32_t pair = (from[i] & 0xFFFFu) | (from[i + 1] << 16);
        std::memcpy(to + i * 2, &pair, 4);
    }
    if (i < count) {
        const uint16_t last = static_cast<uint16_t>(from[i]);
        std::memcpy(to + i * 2, &last, 2);
    }
}

// A strip of `count` indices as the list of its count - 1 lines: libgxm has no line strip (SceGxmPrimitiveType, SDK
// reference, Graphics Internals Guide 4.11).
void write_lines16(uint8_t* to, const uint32_t* strip, uint32_t count) {
    for (uint32_t i = 0; i + 1 < count; i++) {
        const uint32_t line = (strip[i] & 0xFFFFu) | (strip[i + 1] << 16);
        std::memcpy(to + i * 4, &line, 4);
    }
}

void write_lines32(uint8_t* to, const uint32_t* strip, uint32_t count) {
    for (uint32_t i = 0; i + 1 < count; i++) std::memcpy(to + i * 8, strip + i, 8);
}

}  // namespace

Recorder::Recorder(Ring& ring, FrameSlots& slots, Staging& staging) : ring_(ring), slots_(slots), staging_(staging) {
    assert(ring.max_record_bytes() >= sizeof(ClearColourRecord) + kMaxClearRects * sizeof(RECT));
    assert(ring.max_record_bytes() >= sizeof(DrawRecord) + 4 * sizeof(DrawTexture));
}

// A record in the ring, its header written. The caller fills the rest, then commits.
template <class Record>
Record* Recorder::write(RecordType type, uint32_t bytes) {
    Record* record = new (ring_.reserve(bytes)) Record;
    record->header = {static_cast<uint16_t>(type), static_cast<uint16_t>(bytes)};
    return record;
}

const uint8_t* Recorder::reusable(const LastConstants& last, const void* constants, uint32_t bytes) {
    if (last.at == nullptr || last.bytes != bytes ||
        !same_bytes(last.copy, static_cast<const uint8_t*>(constants), bytes))
        return nullptr;
    return last.at;
}

void Recorder::remember(LastConstants& last, const void* constants, uint32_t bytes, const uint8_t* at) {
    if (bytes > kCachedConstantBytes) {
        last.at = nullptr;
        return;
    }
    std::memcpy(last.copy, constants, bytes);
    last.bytes = bytes;
    last.at = at;
}

bool Recorder::submit(const gpu::Draw& d) {
    const bool streamed = d.geometry == nullptr;  // the vertices and indices come with the draw
    const bool strip = streamed && d.state.topology == gpu::TOPOLOGY_LINE_STRIP;
    uint32_t index_count = d.indexCount;
    if (strip) index_count = d.indexCount > 1 ? (d.indexCount - 1) * 2 : 0;
    if (streamed && index_count == 0) return true;  // nothing to draw, as gpu_vulkan.cpp's Submit

    if (!slot_begun_) {
        slots_.begin(frame_);
        slot_begun_ = true;
    }

    const uint32_t vertex_bytes = d.vertexConstants ? d.vertexConstantBytes : 0;
    const uint32_t pixel_bytes = d.pixelConstants ? d.pixelConstantBytes : 0;
    assert(vertex_bytes <= 0xFFFF && pixel_bytes <= 0xFFFF && d.stride <= 0xFFFF);
    const uint8_t* vertex_constants = vertex_bytes ? reusable(last_vertex_constants_, d.vertexConstants, vertex_bytes) : nullptr;
    const uint8_t* pixel_constants = pixel_bytes ? reusable(last_pixel_constants_, d.pixelConstants, pixel_bytes) : nullptr;

    // One block of the slot for everything new this draw brings.
    const bool index32 = streamed && d.vertexCount > 0x10000;
    const uint32_t new_vertex_constants = vertex_constants ? 0 : aligned(vertex_bytes);
    const uint32_t new_pixel_constants = pixel_constants ? 0 : aligned(pixel_bytes);
    const uint32_t stream_bytes = streamed && d.vertices ? d.vertexCount * d.stride : 0;
    const uint32_t indices_bytes = streamed ? index_count * (index32 ? 4 : 2) : 0;
    const uint32_t total = new_vertex_constants + new_pixel_constants + aligned(stream_bytes) + aligned(indices_bytes);
    uint8_t* block = nullptr;
    if (total != 0) {
        block = static_cast<uint8_t*>(slots_.allocate(total, kBlockAlignment));
        if (block == nullptr) {
            stats_.dropped_draws++;
            return false;
        }
    }

    if (new_vertex_constants) {
        std::memcpy(block, d.vertexConstants, vertex_bytes);
        vertex_constants = block;
        remember(last_vertex_constants_, d.vertexConstants, vertex_bytes, block);
        block += new_vertex_constants;
    }
    if (new_pixel_constants) {
        std::memcpy(block, d.pixelConstants, pixel_bytes);
        pixel_constants = block;
        remember(last_pixel_constants_, d.pixelConstants, pixel_bytes, block);
        block += new_pixel_constants;
    }
    const uint8_t* vertices = nullptr;
    if (stream_bytes) {
        std::memcpy(block, d.vertices, stream_bytes);
        vertices = block;
        block += aligned(stream_bytes);
    }
    const uint8_t* indices = nullptr;
    if (indices_bytes) {
        if (strip && index32) write_lines32(block, d.indices, d.indexCount);
        else if (strip) write_lines16(block, d.indices, d.indexCount);
        else if (index32) std::memcpy(block, d.indices, indices_bytes);
        else write_indices16(block, d.indices, index_count);
        indices = block;
    }

    uint32_t mask = 0, textures = 0;
    for (uint32_t i = 0; i < 4; i++) {
        if (d.textures[i]) {
            mask |= 1u << i;
            textures++;
        }
    }
    DrawRecord* r = write<DrawRecord>(RecordType::Draw, sizeof(DrawRecord) + textures * sizeof(DrawTexture));
    r->texture_mask = static_cast<uint8_t>(mask);
    r->stencil_ref = d.stencilRef;
    r->index32 = index32;
    r->without_blur = 0;
    r->colour.set(d.colour);
    r->depth.set(d.depth);
    r->vertex_shader.set(d.vertexShader);
    r->pixel_shader.set(d.pixelShader);
    r->geometry.set(d.geometry);
    r->vertices.set(vertices);
    r->indices.set(indices);
    r->vertex_constants.set(vertex_constants);
    r->pixel_constants.set(pixel_constants);
    r->vertex_count = d.vertexCount;
    r->index_count = index_count;
    r->stride = static_cast<uint16_t>(d.stride);
    r->vertex_constant_bytes = static_cast<uint16_t>(vertex_bytes);
    r->pixel_constant_bytes = static_cast<uint16_t>(pixel_bytes);
    r->unused2 = 0;
    std::memcpy(r->viewport, d.viewport, sizeof r->viewport);
    r->scissor = d.scissor;
    r->state = d.state;
    if (strip) r->state.topology = gpu::TOPOLOGY_LINES;
    std::memcpy(r->blend_factor, d.blendFactor, sizeof r->blend_factor);
    auto* texture = reinterpret_cast<uint8_t*>(r + 1);
    for (uint32_t i = 0; i < 4; i++) {
        if (!d.textures[i]) continue;
        DrawTexture* t = new (texture) DrawTexture;
        t->texture.set(d.textures[i]);
        t->sampler = d.samplers[i];
        texture += sizeof(DrawTexture);
    }
    ring_.commit();
    stats_.draws++;
    return true;
}

bool Recorder::create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, const gpu::SubData* initial) {
    void* data = nullptr;
    if (initial) {
        data = staging_.allocate(texture_data_bytes(desc));
        if (!data) {
            stats_.failed_uploads++;
            return false;
        }
        pack_texture_data(desc, initial, data);
    }
    auto* r = write<CreateTextureRecord>(RecordType::CreateTexture);
    r->texture.set(texture);
    r->data.set(static_cast<uint8_t*>(data));
    r->desc = desc;
    ring_.commit();
    ring_.wake();  // the staging block is released only by the render thread
    return true;
}

bool Recorder::create_geometry(gpu::Geometry* geometry, const float* vertices, UINT stride, UINT vertex_count,
                               const uint32_t* indices, UINT index_count) {
    const uint32_t vertex_bytes = stride * vertex_count;
    auto* block = static_cast<uint8_t*>(staging_.allocate(vertex_bytes + index_count * 4));
    if (!block) {
        stats_.failed_uploads++;
        return false;
    }
    if (vertex_bytes) std::memcpy(block, vertices, vertex_bytes);
    std::memcpy(block + vertex_bytes, indices, static_cast<size_t>(index_count) * 4);
    auto* r = write<CreateGeometryRecord>(RecordType::CreateGeometry);
    r->geometry.set(geometry);
    r->block.set(block);
    r->stride = stride;
    r->vertex_count = vertex_count;
    r->index_count = index_count;
    ring_.commit();
    ring_.wake();
    return true;
}

void Recorder::release_texture(gpu::Texture* texture) {
    if (!texture) return;
    write<ReleaseTextureRecord>(RecordType::ReleaseTexture)->texture.set(texture);
    ring_.commit();
}

void Recorder::release_shader(gpu::Shader* shader) {
    if (!shader) return;
    write<ReleaseShaderRecord>(RecordType::ReleaseShader)->shader.set(shader);
    ring_.commit();
}

void Recorder::release_geometry(gpu::Geometry* geometry) {
    if (!geometry) return;
    write<ReleaseGeometryRecord>(RecordType::ReleaseGeometry)->geometry.set(geometry);
    ring_.commit();
}

void Recorder::clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) {
    const bool all = rects == nullptr;
    if (all) count = 0;
    else if (count == 0) return;
    do {
        const uint32_t part = count < kMaxClearRects ? count : kMaxClearRects;
        auto* r = write<ClearColourRecord>(RecordType::ClearColour, sizeof(ClearColourRecord) + part * sizeof(RECT));
        r->target.set(target);
        std::memcpy(r->rgba, rgba, sizeof r->rgba);
        r->all = all;
        r->count = part;
        if (part) std::memcpy(r + 1, rects, part * sizeof(RECT));
        ring_.commit();
        rects += part;
        count -= part;
    } while (count != 0);
}

void Recorder::clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) {
    auto* r = write<ClearDepthRecord>(RecordType::ClearDepth);
    r->target.set(target);
    r->z = z;
    r->depth = depth;
    r->stencil = stencil;
    r->stencil_value = s;
    r->unused = 0;
    ring_.commit();
}

void Recorder::copy(gpu::Texture* to, gpu::Texture* from) {
    auto* r = write<CopyRecord>(RecordType::Copy);
    r->to.set(to);
    r->from.set(from);
    ring_.commit();
}

bool Recorder::read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) {
    ReadResult result;
    result.pixels = &pixels;
    auto* r = write<ReadRecord>(RecordType::Read);
    r->texture.set(texture);
    r->result.set(&result);
    ring_.commit();
    ring_.drain();
    width = result.width;
    height = result.height;
    return result.ok;
}

void Recorder::create_shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) {
    auto* r = write<CreateShaderRecord>(RecordType::CreateShader);
    r->shader.set(shader);
    r->attributes = attributes;
    r->stage = static_cast<uint16_t>(stage);
    ring_.commit();
}

void Recorder::end_frame(gpu::Texture* back, UINT width, UINT height) {
    auto* r = write<EndFrameRecord>(RecordType::EndFrame);
    r->back.set(back);
    r->width = width;
    r->height = height;
    ring_.commit();
    ring_.wake();  // the rest of the frame goes to the GPU now, not when the next batch is full
}

void Recorder::present() {
    write<PresentRecord>(RecordType::Present);
    ring_.commit();
    ring_.end_frame();
    // The next frame has a slot of its own: nothing written to this one is used again.
    frame_++;
    slot_begun_ = false;
    last_vertex_constants_.at = nullptr;
    last_pixel_constants_.at = nullptr;
}

void Recorder::set_vsync(bool on) {
    write<SetVSyncRecord>(RecordType::SetVSync)->on = on;
    ring_.commit();
}

void Recorder::shutdown() {
    write<ShutdownRecord>(RecordType::Shutdown);
    ring_.commit();
    ring_.drain();
}

}  // namespace jet2::gxm
