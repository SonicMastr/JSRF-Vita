#include "encode.h"

#include <cassert>
#include <chrono>
#include <cstring>
#include <new>

#include "texture_data.h"

namespace jet2::gxm {

namespace {

// Uniform buffers need 4 bytes; 16 keeps a block's float4s on their own vector boundary. (64 is only for buffers the
// GPU writes: SDK reference, Graphics Internals Guide 4.10.) One alignment for a draw's whole block.
constexpr uint32_t kBlockAlignment = 16;
constexpr uint32_t kLineBytes = 64;   // of the GPU's cache (RowSet::whole_lines): vertex constants begin and end one

constexpr uint32_t aligned(uint32_t bytes) { return (bytes + kBlockAlignment - 1) & ~(kBlockAlignment - 1); }
constexpr uint32_t whole_lines(uint32_t bytes) { return (bytes + kLineBytes - 1) & ~(kLineBytes - 1); }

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

Recorder::Recorder(Ring& ring, jet2gxm::FrameSlots& slots, Staging& staging, GpuProgress& progress)
    : ring_(ring), slots_(slots), staging_(staging), progress_(progress) {
    assert(ring.max_record_bytes() >= sizeof(ClearColourRecord) + kMaxClearRects * sizeof(RECT));
    assert(ring.max_record_bytes() >=
           sizeof(DrawRecord) + 4 * sizeof(DrawTexture) + sizeof(RecordPtr<const uint8_t>));
}

// A record in the ring, its header written. The caller fills the rest, then commits.
template <class Record>
Record* Recorder::write(RecordType type, uint32_t bytes) {
    Record* record = new (ring_.reserve(bytes)) Record;
    record->header = {static_cast<uint16_t>(type), static_cast<uint16_t>(bytes)};
    return record;
}

const uint8_t* Recorder::reusable(const LastConstants& last, const void* constants, uint32_t bytes,
                                  uint32_t generation, uint32_t buffer_bytes, uint32_t& size) {
    const uint32_t game_bytes = constants ? bytes : 0;
    size = game_bytes > buffer_bytes ? game_bytes : buffer_bytes;
    if (!last.at || size == 0 || size > last.block_bytes || game_bytes != last.bytes) return nullptr;
    // A block of zeros only serves any draw that sends nothing.
    if (game_bytes != 0 && (generation == 0 || generation != last.generation)) return nullptr;
    return last.at;
}

void Recorder::write_constants(LastConstants& last, uint8_t* to, const void* constants, uint32_t bytes,
                               uint32_t generation, uint32_t size) {
    const uint32_t game_bytes = constants ? bytes : 0;
    if (game_bytes) std::memcpy(to, constants, game_bytes);
    if (size > game_bytes) std::memset(to + game_bytes, 0, size - game_bytes);
    last = LastConstants{to, generation, game_bytes, size};
}

// Rare (the check, in a shot frame), so out of line.
[[gnu::noinline]] const uint8_t* Recorder::write_checked(uint8_t* to, const gpu::Draw& d, const RowSet& rows,
                                                         uint32_t size) {
    constexpr uint32_t kNaN = 0x7FC00000u;
    for (uint32_t at = 0; at < size; at += 4) std::memcpy(to + at, &kNaN, 4);
    const uint32_t game_bytes = d.vertexConstants ? d.vertexConstantBytes : 0;
    stats_.vertex_constant_bytes += kRowBytes * write_rows(to, d.vertexConstants, game_bytes, rows) + aligned(size);
    uint8_t* whole = to + whole_lines(size);
    LastConstants nothing;
    write_constants(nothing, whole, d.vertexConstants, d.vertexConstantBytes, 0, size);
    last_vertex_constants_.at = nullptr;   // no other draw uses either
    return whole;
}

void Recorder::wait_for_gpu(uint32_t frame) {
    if (!frame_done(progress_.completed(), frame)) {
        const auto from = std::chrono::steady_clock::now();
        ring_.wake();  // the render thread must have the whole of that frame
        progress_.wait_until(frame);
        stats_.gpu_waits++;
        stats_.gpu_wait_ns += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - from).count());
    }
    slots_.retire(progress_.completed());
}

uint8_t* Recorder::allocate(uint32_t bytes, uint32_t alignment) {
    if (!slot_begun_) {
        slots_.retire(progress_.completed());
        while (!slots_.begin_frame(frame_)) wait_for_gpu(slots_.blocking_serial());
        slot_begun_ = true;
    }
    uint32_t offset = 0;
    for (;;) {
        // A frame that fills its slot continues into the next one.
        void* at = slots_.alloc(bytes, alignment, offset);
        if (at) return static_cast<uint8_t*>(at);
        if (!slots_.waiting_can_help()) return nullptr;
        wait_for_gpu(slots_.blocking_serial());
    }
}

bool Recorder::submit(const gpu::Draw& d, const DrawInfo& info) {
    const bool streamed = d.geometry == nullptr;  // the vertices and indices come with the draw
    const bool strip = streamed && d.state.topology == gpu::TOPOLOGY_LINE_STRIP;
    uint32_t index_count = d.indexCount;
    if (strip) index_count = d.indexCount > 1 ? (d.indexCount - 1) * 2 : 0;
    if (streamed && index_count == 0) return true;  // nothing to draw, as gpu_vulkan.cpp's Submit
    assert(d.stride <= 0xFFFF);

    // Another colour or depth target ends the scene, and so does a target this draw samples (the sink's materialise).
    if (d.colour != scene_colour_ || d.depth != scene_depth_ || info.samples_target) {
        scene_colour_ = d.colour;
        scene_depth_ = d.depth;
        scene_may_end();
    }

    uint32_t vertex_size = 0, pixel_size = 0;
    const uint8_t* vertex_constants = reusable(last_vertex_constants_, d.vertexConstants, d.vertexConstantBytes,
                                               info.vertex_generation, info.vertex_buffer_bytes, vertex_size);
    const uint8_t* pixel_constants = reusable(last_pixel_constants_, d.pixelConstants, d.pixelConstantBytes,
                                              info.pixel_generation, info.pixel_buffer_bytes, pixel_size);
    assert(vertex_size <= 0xFFFF && pixel_size <= 0xFFFF);
    const bool checked = info.check_rows && info.vertex_rows != nullptr && by_rows(vertex_size);
    if (checked) vertex_constants = nullptr;   // two blocks of its own
    // The rows the slot's block lacks of those this draw reads: written into it while the GPU cannot have read it,
    // else the draw takes a block of its own. A row once written stays as it is. A block is written by whole lines of
    // the GPU's cache: libgxm splits a scene into several jobs when a ring buffer runs short (Graphics Internals
    // Guide, "Ring-buffer sizing"), and a line an earlier job read may still be cached, so no row is ever added to it.
    RowSet lacking;
    bool top_up = false;
    if (vertex_constants != nullptr && !held_.all) {
        lacking = (info.vertex_rows ? *info.vertex_rows : RowSet::first(vertex_size / kRowBytes)).without(held_.rows);
        if (!lacking.empty()) {
            lacking = lacking.whole_lines() & RowSet::first(vertex_size / kRowBytes);
            if (held_.scene == scene_) top_up = true;
            else vertex_constants = nullptr;
        }
    }

    // One block of the slot for everything new this draw brings.
    const bool index32 = streamed && d.vertexCount > 0x10000;
    const uint32_t new_vertex_constants = vertex_constants ? 0 : whole_lines(vertex_size) * (checked ? 2 : 1);
    const uint32_t new_pixel_constants = pixel_constants ? 0 : aligned(pixel_size);
    const uint32_t stream_bytes = streamed && d.vertices ? d.vertexCount * d.stride : 0;
    const uint32_t indices_bytes = streamed ? index_count * (index32 ? 4 : 2) : 0;
    const uint32_t new_streams = aligned(stream_bytes) + aligned(indices_bytes);
    const uint32_t total = new_vertex_constants + new_pixel_constants + new_streams;
    uint8_t* block = nullptr;
    if (total != 0) {
        block = allocate(total, new_vertex_constants ? kLineBytes : kBlockAlignment);
        if (block == nullptr) {
            stats_.dropped_draws++;
            return false;
        }
        stats_.slot_bytes += total;
        stats_.vertex_constant_blocks += new_vertex_constants != 0;
        stats_.pixel_constant_bytes += new_pixel_constants;
        stats_.pixel_constant_blocks += new_pixel_constants != 0;
        stats_.stream_bytes += new_streams;
        stats_.stream_blocks += new_streams != 0;
    }

    stats_.whole_palette_draws += info.whole_palette;
    const uint8_t* whole_constants = nullptr;   // the check's second block
    if (new_vertex_constants) {
        if (checked) {
            whole_constants = write_checked(block, d, *info.vertex_rows, vertex_size);
        } else if (info.vertex_rows != nullptr && by_rows(vertex_size)) {
            assert(info.vertex_rows->without(RowSet::first(vertex_size / kRowBytes)).empty());
            const uint32_t game_bytes = d.vertexConstants ? d.vertexConstantBytes : 0;
            const RowSet rows = info.vertex_rows->whole_lines() & RowSet::first(vertex_size / kRowBytes);
            stats_.vertex_constant_bytes += kRowBytes * write_rows(block, d.vertexConstants, game_bytes, rows);
            last_vertex_constants_ = LastConstants{block, info.vertex_generation, game_bytes, vertex_size};
            held_ = HeldRows{rows, false, scene_};
        } else {
            write_constants(last_vertex_constants_, block, d.vertexConstants, d.vertexConstantBytes,
                            info.vertex_generation, vertex_size);
            held_.all = true;
            stats_.vertex_constant_bytes += vertex_size;
        }
        vertex_constants = block;
        block += new_vertex_constants;
    } else if (top_up) {
        const uint32_t game_bytes = d.vertexConstants ? d.vertexConstantBytes : 0;
        stats_.vertex_constant_bytes +=
            kRowBytes * write_rows(const_cast<uint8_t*>(vertex_constants), d.vertexConstants, game_bytes, lacking);
        held_.rows |= lacking;
    }
    if (new_pixel_constants) {
        write_constants(last_pixel_constants_, block, d.pixelConstants, d.pixelConstantBytes, info.pixel_generation,
                        pixel_size);
        pixel_constants = block;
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
        if (info.textures[i]) {
            mask |= 1u << i;
            textures++;
        }
    }
    const uint32_t record_bytes = sizeof(DrawRecord) + textures * sizeof(DrawTexture) +
                                  (whole_constants ? sizeof(RecordPtr<const uint8_t>) : 0);
    DrawRecord* r = write<DrawRecord>(RecordType::Draw, record_bytes);
    r->whole_constants = whole_constants != nullptr;
    r->texture_mask = static_cast<uint8_t>(mask);
    r->stencil_ref = d.stencilRef;
    r->index32 = index32;
    r->without_blur = info.without_blur;
    r->without_scale = info.without_scale;
    r->blend_off_by_region = info.blend_off_by_region;
    r->proven_outside = info.proven_outside;
    r->alpha = info.alpha;
    r->colour.set(d.colour);
    r->depth.set(d.depth);
    r->vertex_shader.set(d.vertexShader);
    r->pixel_shader.set(d.pixelShader);
    r->geometry.set(d.geometry);
    r->vertices.set(vertices);
    r->indices.set(indices);
    r->vertex_constants.set(vertex_size ? vertex_constants : nullptr);
    r->pixel_constants.set(pixel_size ? pixel_constants : nullptr);
    r->vertex_count = d.vertexCount;
    r->index_count = index_count;
    r->stride = static_cast<uint16_t>(d.stride);
    r->vertex_constant_bytes = static_cast<uint16_t>(vertex_size);
    r->pixel_constant_bytes = static_cast<uint16_t>(pixel_size);
    r->blend_off = info.blend_off;
    std::memcpy(r->viewport, d.viewport, sizeof r->viewport);
    r->scissor = d.scissor;
    r->state = d.state;
    if (strip) r->state.topology = gpu::TOPOLOGY_LINES;
    std::memcpy(r->blend_factor, d.blendFactor, sizeof r->blend_factor);
    auto* texture = reinterpret_cast<uint8_t*>(r + 1);
    for (uint32_t i = 0; i < 4; i++) {
        if (!info.textures[i]) continue;
        DrawTexture* t = new (texture) DrawTexture;
        t->texture.set(info.textures[i]);
        t->sampler = *info.samplers[i];
        texture += sizeof(DrawTexture);
    }
    if (whole_constants) (new (texture) RecordPtr<const uint8_t>)->set(whole_constants);
    ring_.commit();
    ring_.publish();  // the render thread is to see a draw at once; other records wait for their group (spec M30-D17)
    stats_.draws++;
    return true;
}

bool Recorder::create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, const gpu::SubData* initial,
                              void** shared) {
    void* data = nullptr;
    if (initial) {
        data = staging_.allocate(texture_data_bytes(desc));
        if (!data) {
            stats_.failed_uploads++;
            return false;
        }
        pack_texture_data(desc, initial, data);
    }
    // before the record: the render thread may release the block as soon as it has it
    if (shared) *shared = data && staging_.share(data) ? data : nullptr;
    auto* r = write<CreateTextureRecord>(RecordType::CreateTexture);
    r->texture.set(texture);
    r->data.set(static_cast<uint8_t*>(data));
    r->desc = desc;
    ring_.commit();
    ring_.wake();  // the staging block is released only by the render thread
    return true;
}

bool Recorder::create_geometry(gpu::Geometry* geometry, const float* vertices, UINT stride, UINT vertex_count,
                               const uint32_t* indices, UINT index_count, void** shared) {
    const uint32_t vertex_bytes = stride * vertex_count;
    auto* block = static_cast<uint8_t*>(staging_.allocate(vertex_bytes + index_count * 4));
    if (!block) {
        stats_.failed_uploads++;
        return false;
    }
    if (vertex_bytes) std::memcpy(block, vertices, vertex_bytes);
    std::memcpy(block + vertex_bytes, indices, static_cast<size_t>(index_count) * 4);
    if (shared) *shared = staging_.share(block) ? block : nullptr;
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

void Recorder::texture_scanned(gpu::Texture* texture, const TextureFacts& facts) {
    auto* r = write<TextureScannedRecord>(RecordType::TextureScanned);
    r->texture.set(texture);
    r->facts = facts;
    ring_.commit();
}

void Recorder::release_texture(gpu::Texture* texture) {
    if (!texture) return;
    scene_may_end();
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
    scene_may_end();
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
    scene_may_end();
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
    scene_may_end();
    auto* r = write<CopyRecord>(RecordType::Copy);
    r->to.set(to);
    r->from.set(from);
    ring_.commit();
}

bool Recorder::read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) {
    ReadResult result;
    result.pixels = &pixels;
    scene_may_end();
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
    scene_may_end();
    auto* r = write<EndFrameRecord>(RecordType::EndFrame);
    r->back.set(back);
    r->width = width;
    r->height = height;
    r->left_out_draws = left_out_draws_;
    r->left_out_indices = left_out_indices_;
    r->cells_meshes = cells_meshes_;
    r->cells_bytes = cells_bytes_;
    left_out_draws_ = left_out_indices_ = 0;
    ring_.commit();
    ring_.wake();  // the rest of the frame goes to the GPU now, not when the next batch is full
    ended_ = true;
}

void Recorder::present() {
    write<PresentRecord>(RecordType::Present);
    ring_.commit();
    ring_.end_frame();
    // The next frame has a slot of its own: nothing written to this one is used again.
    frame_++;
    slot_begun_ = false;
    ended_ = false;
    scene_may_end();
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
