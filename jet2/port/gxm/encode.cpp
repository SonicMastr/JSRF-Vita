#include "encode.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../device/compare.h"
#include "../profile/ab_switch.h"
#include "texture_data.h"

namespace jet2::gxm {

namespace {

// Uniform buffers need 4 bytes; 16 keeps a block's float4s on their own vector boundary. (64 is only for buffers the
// GPU writes: SDK reference, Graphics Internals Guide 4.10.) One alignment for a draw's whole block.
constexpr uint32_t kBlockAlignment = 16;
constexpr uint32_t kLineBytes = 64;   // of the GPU's cache (RowSet::whole_lines): vertex constants begin and end one

constexpr uint32_t aligned(uint32_t bytes) { return (bytes + kBlockAlignment - 1) & ~(kBlockAlignment - 1); }
constexpr uint32_t whole_lines(uint32_t bytes) { return (bytes + kLineBytes - 1) & ~(kLineBytes - 1); }

// M33a's speed switches (profile/ab_switch.h). Each way writes and draws the same, so each may turn at any draw.
// Draws are published in the ring's groups (Ring::commit), not one by one: the release store of the head waits for the
// writes to the uncached slot memory to finish (a barrier).
jet2::ab::Switch group_publish("JET2_M33_GXM_PUBLISH");
// A draw record leaves out what is the same as the draw before (records.h DrawRecord).
jet2::ab::Switch record_as_before("JET2_M33_GXM_RECORD");
// The vertex constants' rows are written from the runs of lines their maker made once (DrawInfo::vertex_spans), and the
// block's lines are kept in one word; else the rows are walked bit by bit each draw (constant_rows.h).
jet2::ab::Switch from_row_spans("JET2_M49_ROW_SPANS");
// A draw record's writer does not compare a part whose generation it has seen (DrawInfo), compares the others in core
// registers, and asks for the record's lines in the ring before it works out what goes into them.
jet2::ab::Switch quick_record("JET2_M49_RECORD");

// A check of the row copies has failed (check_row_copies): written at start-up, before the recording thread begins.
bool row_copies_failed = false;

// Whether `words` 32-bit words are the same, without a call of memcmp.
template <uint32_t Words>
bool same_words(const void* a, const void* b) {
    uint32_t x[Words], y[Words], difference = 0;
    std::memcpy(x, a, sizeof x);
    std::memcpy(y, b, sizeof y);
    for (uint32_t i = 0; i < Words; i++) difference |= x[i] ^ y[i];
    return difference == 0;
}

// Whether `words` words differ. In core registers, or as same_words, which clang makes a NEON compare of: the answer's
// move to a core register then waits for the NEON pipeline (device/compare.h).
template <uint32_t Words>
__attribute__((always_inline)) inline bool differ(const void* a, const void* b, bool in_core) {
    return in_core ? jet2::device::words_differ_few<Words>(a, b) : !same_words<Words>(a, b);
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

namespace {

bool counting_asked_for() {
    const char* value = std::getenv("JET2_M49_COUNT");
    return value != nullptr && std::strcmp(value, "1") == 0;
}

}  // namespace

std::string rows_line(const RecorderStats& now, const RecorderStats& before, uint64_t frames) {
    const auto a_frame = [frames](uint64_t after, uint64_t from) {
        return static_cast<unsigned>(frames != 0 ? (after - from) / frames : 0);
    };
    char line[200];
    std::snprintf(line, sizeof line,
                  "gxm: constant rows a frame: %u blocks in %u runs, %u topped up; of %u draws %u read the rows of the "
                  "draw before, %u had its program",
                  a_frame(now.vertex_constant_blocks, before.vertex_constant_blocks),
                  a_frame(now.vertex_block_spans, before.vertex_block_spans),
                  a_frame(now.vertex_top_ups, before.vertex_top_ups), a_frame(now.draws, before.draws),
                  a_frame(now.same_rows_draws, before.same_rows_draws),
                  a_frame(now.same_program_draws, before.same_program_draws));
    return line;
}

[[gnu::noinline]] void Recorder::count_rows(const gpu::Draw& d, const DrawInfo& info, bool new_block, bool top_up) {
    stats_.vertex_top_ups += top_up;
    if (info.vertex_spans != nullptr) {
        if (new_block) stats_.vertex_block_spans += info.vertex_spans->count;
        stats_.same_rows_draws += info.vertex_spans->lines == counted_lines_;
        counted_lines_ = info.vertex_spans->lines;
    }
    stats_.same_program_draws += d.vertexShader == counted_program_;
    counted_program_ = d.vertexShader;
}

Recorder::Recorder(Ring& ring, jet2gxm::FrameSlots& slots, Staging& staging, GpuProgress& progress)
    : ring_(ring), slots_(slots), staging_(staging), progress_(progress), counting_(counting_asked_for()) {
    assert(ring.max_record_bytes() >= sizeof(ClearColourRecord) + kMaxClearRects * sizeof(RECT));
    assert(ring.max_record_bytes() >= kMaxDrawRecordBytes);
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
    stats_.vertex_constant_bytes +=
        kRowBytes * write_rows(to, d.vertexConstants, game_bytes, rows) + aligned(size);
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
    const bool new_scene = d.colour != scene_colour_ || d.depth != scene_depth_ || info.samples_target;
    if (new_scene) {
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
    // The draw's rows from its spans, unless the block it would reuse was written from a set, or has another size (its
    // lines were clipped to its own rows): then the set is walked for it, as with the switch off.
    const uint32_t block_rows = vertex_size / kRowBytes;
    const RowSpans* spans = nullptr;
    if (info.vertex_spans != nullptr && !checked && by_rows(vertex_size) && row_spans_usable() && from_row_spans.on() &&
        (vertex_constants == nullptr || held_.all || (held_.by_lines && held_.block_rows == block_rows)))
        spans = info.vertex_spans;
    // The rows the slot's block lacks of those this draw reads: written into it while the GPU cannot have read it,
    // else the draw takes a block of its own. A row once written stays as it is. A block is written by whole lines of
    // the GPU's cache: libgxm splits a scene into several jobs when a ring buffer runs short (Graphics Internals
    // Guide, "Ring-buffer sizing"), and a line an earlier job read may still be cached, so no row is ever added to it.
    RowSet lacking;
    uint64_t lacking_lines = 0;   // of `spans`
    bool top_up = false;
    if (vertex_constants != nullptr && !held_.all) {
        if (spans != nullptr) {
            lacking_lines = spans->lines & first_lines(block_rows) & ~held_.lines;
            if (lacking_lines != 0) {
                if (held_.scene == scene_) top_up = true;
                else vertex_constants = nullptr;
            }
        } else {
            if (held_.by_lines) {
                held_.rows = rows_of_lines(held_.lines) & RowSet::first(held_.block_rows);
                held_.by_lines = false;
            }
            lacking = (info.vertex_rows ? *info.vertex_rows : RowSet::first(block_rows)).without(held_.rows);
            if (!lacking.empty()) {
                lacking = lacking.whole_lines() & RowSet::first(block_rows);
                if (held_.scene == scene_) top_up = true;
                else vertex_constants = nullptr;
            }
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
    if (counting_) count_rows(d, info, new_vertex_constants != 0, top_up);
    const uint8_t* whole_constants = nullptr;   // the check's second block
    if (new_vertex_constants) {
        if (checked) {
            whole_constants = write_checked(block, d, *info.vertex_rows, vertex_size);
        } else if (spans != nullptr) {
            const uint64_t lines = spans->lines & first_lines(block_rows);
            assert(lines == spans->lines);   // no row past the program's buffer
            const uint32_t game_bytes = d.vertexConstants ? d.vertexConstantBytes : 0;
            stats_.vertex_constant_bytes +=
                kRowBytes * write_spans(block, d.vertexConstants, game_bytes, *spans, block_rows);
            last_vertex_constants_ = LastConstants{block, info.vertex_generation, game_bytes, vertex_size};
            held_.all = false;
            held_.scene = scene_;
            held_.by_lines = true;
            held_.lines = lines;
            held_.block_rows = block_rows;
        } else if (info.vertex_rows != nullptr && by_rows(vertex_size)) {
            assert(info.vertex_rows->without(RowSet::first(vertex_size / kRowBytes)).empty());
            const uint32_t game_bytes = d.vertexConstants ? d.vertexConstantBytes : 0;
            const RowSet rows = info.vertex_rows->whole_lines() & RowSet::first(vertex_size / kRowBytes);
            stats_.vertex_constant_bytes +=
                kRowBytes * write_rows(block, d.vertexConstants, game_bytes, rows);
            last_vertex_constants_ = LastConstants{block, info.vertex_generation, game_bytes, vertex_size};
            held_ = HeldRows{rows, false, scene_};
            held_.block_rows = block_rows;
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
        uint8_t* const to = const_cast<uint8_t*>(vertex_constants);
        if (spans != nullptr) {
            stats_.vertex_constant_bytes +=
                kRowBytes * write_lines(to, d.vertexConstants, game_bytes, lacking_lines, block_rows);
            held_.lines |= lacking_lines;
        } else {
            stats_.vertex_constant_bytes += kRowBytes * write_rows(to, d.vertexConstants, game_bytes, lacking);
            held_.rows |= lacking;
        }
    }
    if (new_pixel_constants) {
        facts_stale_ = true;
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

    finish(write_draw(d, info, DrawValues{index32, strip, index_count, vertex_size, pixel_size, vertices, indices,
                                          vertex_constants, pixel_constants, whole_constants}));
    // Published one by one, the render thread sees a draw at once. In groups, it sees at once the draw of a new target,
    // which is what ends the scene before it (and the GPU starts on a scene only at its end), so it does not run dry
    // at a scene's end. The rest it sees with its group, every eight records (ring.h, a few draws later), and all of
    // them at once at the frame's end and before this thread waits for anything (Ring::wake; spec M30-D17).
    if (!group_publish.on() || new_scene) ring_.publish();
    stats_.draws++;
    return true;
}

namespace {

// What the decisions read of the pixel constants (records.h PixelFacts).
PixelFacts pixel_facts(const void* constants, uint32_t bytes) {
    const auto at = [&](uint32_t offset) {
        float value = -1;
        if (offset + sizeof value <= bytes)
            std::memcpy(&value, static_cast<const uint8_t*>(constants) + offset, sizeof value);
        return value;
    };
    PixelFacts facts;
    facts.bytes = bytes;
    facts.factor = at(kTextureFactorAlphaBytes);
    facts.reference = at(kAlphaReferenceBytes);
    for (uint32_t stage = 0; stage < 4; stage++)
        for (uint32_t i = 0; i < 3; i++) facts.scale[stage][i] = at(kTextureScaleBytes + 16 * stage + 4 * i);
    return facts;
}

}  // namespace

// The draw's record: the head, and the parts that are not as the draw before left them (records.h).
RecordHeader* Recorder::write_draw(const gpu::Draw& d, const DrawInfo& info, const DrawValues& v) {
    gpu::State state = d.state;
    if (v.strip) state.topology = gpu::TOPOLOGY_LINES;
    const bool compare = sent_any_ && record_as_before.on();
    const bool quick = quick_record.on();
    if (quick) ring_.expect_write();
    // What the generations say is already in sent_.
    const auto sent_already = [quick](uint32_t generation, uint32_t sent) {
        return quick && generation != 0 && generation == sent;
    };
    uint8_t parts = v.whole_constants ? kDrawWholeConstants : 0;
    // Without a byte of them the decisions read nothing of them, as when there are none.
    const bool given = d.pixelConstants != nullptr && d.pixelConstantBytes != 0;
    if (completer_ && given && facts_stale_) parts |= kDrawPixelFacts;
    if (completer_ && info.vertex_alpha_given) parts |= kDrawVertexAlpha;
    if (info.runs != nullptr) parts |= kDrawRuns;
    if (!compare || d.colour != sent_.colour || d.depth != sent_.depth) parts |= kDrawTargets;
    static_assert(sizeof(gpu::State) % 4 == 0 && sizeof(RECT) % 4 == 0 && sizeof(gpu::Sampler) % 4 == 0, "");
    if (!compare || (!sent_already(info.view_generation, sent_view_generation_) &&
                     (differ<4>(d.viewport, sent_.view.viewport, quick) ||
                      differ<sizeof(RECT) / 4>(&d.scissor, &sent_.view.scissor, quick))))
        parts |= kDrawView;
    const bool same_state = compare && sent_already(info.state_generation, sent_state_generation_);
    // the topology is not the generation's: the draw's own, and a strip's is changed here
    if (!compare || (same_state ? state.topology != sent_.state.topology
                                : differ<sizeof state / 4>(&state, &sent_.state, quick)))
        parts |= kDrawState;
    if (!compare || (!same_state && differ<4>(d.blendFactor, sent_.blend_factor, quick))) parts |= kDrawBlend;
    uint32_t mask = 0, samplers = 0;
    uint32_t bytes = sizeof(DrawRecord);
    for (uint32_t i = 0; i < 4; i++) {
        if (!info.textures[i]) continue;
        mask |= 1u << i;
        bytes += sizeof(RecordPtr<gpu::Texture>);
        if (!compare || !(sent_samplers_ >> i & 1) ||
            (!sent_already(info.sampler_generation[i], sent_sampler_generation_[i]) &&
             differ<sizeof(gpu::Sampler) / 4>(info.samplers[i], &sent_.samplers[i], quick))) {
            samplers |= 1u << i;
            bytes += sizeof(gpu::Sampler);
        }
    }
    if (parts & kDrawTargets) bytes += sizeof(DrawTargets);
    if (parts & kDrawView) bytes += sizeof(DrawView);
    if (parts & kDrawState) bytes += sizeof state;
    if (parts & kDrawBlend) bytes += sizeof sent_.blend_factor;
    if (parts & kDrawWholeConstants) bytes += sizeof(RecordPtr<const uint8_t>);
    if (parts & kDrawPixelFacts) bytes += sizeof(PixelFacts);
    if (parts & kDrawVertexAlpha) bytes += sizeof(VertexAlphaFacts);
    if (parts & kDrawRuns) bytes += list_bytes(*info.runs);

    // Written front to back, in the order of its lines.
    DrawRecord* r = write<DrawRecord>(RecordType::Draw, bytes);
    r->texture_mask = static_cast<uint8_t>(mask);
    r->sampler_mask = static_cast<uint8_t>(samplers);
    r->parts = parts;
    r->stencil_ref = d.stencilRef;
    r->index32 = v.index32;
    r->without_blur = info.without_blur;
    r->without_scale = info.without_scale;
    r->blend_off_by_region = info.blend_off_by_region;
    r->left_out = 0;
    r->pixel_constants_given = given;
    r->alpha = info.alpha;
    r->blend_off = info.blend_off;
    r->vertex_shader.set(d.vertexShader);
    r->pixel_shader.set(d.pixelShader);
    r->geometry.set(d.geometry);
    r->vertices.set(v.vertices);
    r->indices.set(v.indices);
    r->vertex_constants.set(v.vertex_size ? v.vertex_constants : nullptr);
    r->pixel_constants.set(v.pixel_size ? v.pixel_constants : nullptr);
    r->vertex_count = d.vertexCount;
    r->index_count = v.index_count;
    r->stride = static_cast<uint16_t>(d.stride);
    r->vertex_constant_bytes = static_cast<uint16_t>(v.vertex_size);
    r->pixel_constant_bytes = static_cast<uint16_t>(v.pixel_size);
    r->unused = 0;
    auto* at = reinterpret_cast<uint8_t*>(r + 1);
    const auto part = [&at](const void* from, uint32_t size) {
        std::memcpy(at, from, size);
        at += size;
    };
    if (parts & kDrawTargets) {
        sent_.colour = d.colour;
        sent_.depth = d.depth;
        DrawTargets targets;
        targets.colour.set(d.colour);
        targets.depth.set(d.depth);
        part(&targets, sizeof targets);
    }
    if (parts & kDrawView) {
        std::memcpy(sent_.view.viewport, d.viewport, sizeof sent_.view.viewport);
        sent_.view.scissor = d.scissor;
        part(&sent_.view, sizeof sent_.view);
    }
    if (parts & kDrawState) {
        sent_.state = state;
        part(&state, sizeof state);
    }
    if (parts & kDrawBlend) {
        std::memcpy(sent_.blend_factor, d.blendFactor, sizeof sent_.blend_factor);
        part(d.blendFactor, sizeof sent_.blend_factor);
    }
    for (uint32_t i = 0; i < 4; i++) {
        if (!(mask >> i & 1)) continue;
        RecordPtr<gpu::Texture> texture;
        texture.set(info.textures[i]);
        part(&texture, sizeof texture);
    }
    for (uint32_t i = 0; i < 4; i++) {
        if (!(samplers >> i & 1)) continue;
        sent_.samplers[i] = *info.samplers[i];
        part(info.samplers[i], sizeof(gpu::Sampler));
    }
    sent_samplers_ = static_cast<uint8_t>(sent_samplers_ | samplers);
    if (parts & kDrawWholeConstants) {
        RecordPtr<const uint8_t> whole;
        whole.set(v.whole_constants);
        part(&whole, sizeof whole);
    }
    if (parts & kDrawPixelFacts) {
        const PixelFacts facts = pixel_facts(d.pixelConstants, d.pixelConstantBytes);
        part(&facts, sizeof facts);
        facts_stale_ = false;
    }
    if (parts & kDrawVertexAlpha) part(&info.vertex_alpha, sizeof info.vertex_alpha);
    if (parts & kDrawRuns) part(info.runs, list_bytes(*info.runs));   // with its ranges, which follow it
    assert(at == reinterpret_cast<uint8_t*>(r) + bytes);
    sent_any_ = true;
    // sent_ holds this draw's parts now, sent or found the same, with the switch either way.
    sent_view_generation_ = info.view_generation;
    sent_state_generation_ = info.state_generation;
    for (uint32_t i = 0; i < 4; i++)
        if (mask >> i & 1) sent_sampler_generation_[i] = info.sampler_generation[i];
    stats_.draw_record_bytes += bytes;
    return &r->header;
}

void* stage_texture(Staging& staging, const gpu::TextureDesc& desc, const gpu::SubData* initial, void** shared) {
    void* const data = staging.allocate(texture_data_bytes(desc));
    if (!data) return nullptr;
    pack_texture_data(desc, initial, data);
    // before the record: the render thread may release the block as soon as it has it
    if (shared) *shared = staging.share(data) ? data : nullptr;
    return data;
}

void* stage_geometry(Staging& staging, const float* vertices, UINT stride, UINT vertex_count, const uint32_t* indices,
                     UINT index_count, void** shared) {
    const uint32_t vertex_bytes = stride * vertex_count;
    auto* block = static_cast<uint8_t*>(staging.allocate(vertex_bytes + index_count * 4));
    if (!block) return nullptr;
    if (vertex_bytes) std::memcpy(block, vertices, vertex_bytes);
    std::memcpy(block + vertex_bytes, indices, static_cast<size_t>(index_count) * 4);
    if (shared) *shared = staging.share(block) ? block : nullptr;
    return block;
}

bool Recorder::create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, const gpu::SubData* initial,
                              void** shared) {
    void* data = nullptr;
    if (shared) *shared = nullptr;
    if (initial) {
        data = stage_texture(staging_, desc, initial, shared);
        if (!data) {
            stats_.failed_uploads++;
            return false;
        }
    }
    record_texture(texture, desc, data);
    return true;
}

void Recorder::record_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* staged) {
    auto* r = write<CreateTextureRecord>(RecordType::CreateTexture);
    r->texture.set(texture);
    r->data.set(static_cast<uint8_t*>(staged));
    r->desc = desc;
    ring_.commit();
    ring_.wake();  // the staging block is released only by the render thread
}

bool Recorder::create_geometry(gpu::Geometry* geometry, const float* vertices, UINT stride, UINT vertex_count,
                               const uint32_t* indices, UINT index_count, void** shared) {
    void* const block = stage_geometry(staging_, vertices, stride, vertex_count, indices, index_count, shared);
    if (!block) {
        stats_.failed_uploads++;
        return false;
    }
    record_geometry(geometry, block, stride, vertex_count, index_count);
    return true;
}

void Recorder::record_geometry(gpu::Geometry* geometry, void* staged, UINT stride, UINT vertex_count,
                               UINT index_count) {
    auto* r = write<CreateGeometryRecord>(RecordType::CreateGeometry);
    r->geometry.set(geometry);
    r->block.set(static_cast<uint8_t*>(staged));
    r->stride = stride;
    r->vertex_count = vertex_count;
    r->index_count = index_count;
    ring_.commit();
    ring_.wake();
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
    finish(&r->header);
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
    finish(&r->header);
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

bool row_spans_usable() { return !row_copies_failed; }

RowCheck check_row_copies(const RowCopies& copies) {
    // The block is 64 rows: less than a program's largest, so that the check is short (some 300 KB written in all), and
    // more than the seven lines of the longest run.
    constexpr uint32_t kRows = 64, kBytes = kRows * kRowBytes, kGuard = 64;
    struct Case {
        uint64_t lines;
        uint32_t block_rows, game_bytes;
    };
    constexpr Case kCases[] = {
        {0x4, kRows, kBytes},                 // one line
        {0x1, kRows, kBytes},                 // runs of 1,
        {0x6, kRows, kBytes},                 // 2,
        {0x38, kRows, kBytes},                // 3
        {0x7F, kRows, kBytes},                // and 7 lines
        {0xFEED, kRows, kBytes},              // runs with gaps
        {0xFFFF, 34, kBytes},                 // clipped by the block's size inside a line
        {0xFEED, 20, kBytes},                 // and between two lines
        {0xFFFF, kRows, 10 * kRowBytes + 8},  // the game's bytes end inside a row and a line
    };
    alignas(16) uint8_t source[kBytes + 16];
    alignas(kLineBytes) uint8_t wanted[kGuard + kBytes + kGuard], got[sizeof wanted];
    for (uint32_t i = 0; i < sizeof source; i++) source[i] = static_cast<uint8_t>(i * 7 + 1);
    RowCheck check;
    for (const Case& c : kCases) {
        for (uint32_t offset = 0; offset < 16; offset += 4) {
            const uint8_t* const from = source + offset;
            std::memset(wanted, 0xCD, sizeof wanted);
            write_rows(wanted + kGuard, from, c.game_bytes, rows_of_lines(c.lines) & RowSet::first(c.block_rows));
            const RowSpans spans = row_spans(rows_of_lines(c.lines));
            for (const bool by_spans : {true, false}) {
                std::memset(got, 0xCD, sizeof got);
                if (by_spans) copies.spans(got + kGuard, from, c.game_bytes, spans, c.block_rows);
                else copies.lines(got + kGuard, from, c.game_bytes, c.lines, c.block_rows);
                ++check.cases;
                check.failures += std::memcmp(got, wanted, sizeof got) != 0;
            }
        }
    }
    row_copies_failed = check.failures != 0;
    return check;
}

}  // namespace jet2::gxm
