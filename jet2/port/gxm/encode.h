// The producer's side, on the device layer's thread (gpu_gxm.h): one method for each gpu.h operation the render thread
// must carry out. The gpu::Texture, gpu::Shader and gpu::Geometry objects are the device's: it makes them (and reports
// failure) before recording, and frees them when the sink plays their release.
//
// All methods are for one thread only. gpu.h lets compile threads call CreateShader and ShaderCached; with
// ShaderCached always true (renderer design 3) device.cpp creates shaders on the device layer's thread and starts none.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "constant_rows.h"
#include "frame_memory.h"
#include "frame_slots.h"
#include "gpu.h"
#include "gpu_progress.h"
#include "records.h"
#include "ring.h"

namespace jet2::gxm {

struct RecorderStats {
    uint64_t draws = 0;           // recorded
    uint64_t dropped_draws = 0;   // the frame's slots could not hold them
    uint64_t failed_uploads = 0;  // no staging memory for a texture or geometry
    uint64_t slot_bytes = 0;      // taken in the frame slots
    uint64_t draw_record_bytes = 0;  // of the draws' records in the ring
    // By kind. A block is one draw's new part of that kind; a reused constant block is not one. vertex_constant_bytes
    // is what was written: of a block only the rows its draws read (DrawInfo::vertex_rows), so it can be less than the
    // block; for the other kinds the bytes are the blocks'.
    uint64_t vertex_constant_bytes = 0, vertex_constant_blocks = 0;
    uint64_t pixel_constant_bytes = 0, pixel_constant_blocks = 0;
    uint64_t stream_bytes = 0, stream_blocks = 0;  // the vertices and indices of draws that bring them
    uint64_t whole_palette_draws = 0;  // DrawInfo::whole_palette
    // Counted with JET2_M49_COUNT=1 (rows_line): the runs of lines of the new vertex blocks, the blocks topped up, and
    // of all draws those whose rows lie in the lines of the draw before's, or whose vertex program is the same.
    uint64_t vertex_block_spans = 0, vertex_top_ups = 0, same_rows_draws = 0, same_program_draws = 0;
    uint64_t slot_overflows = 0;  // extra slots taken by frames that filled theirs
    uint64_t gpu_waits = 0;       // times the device layer's thread waited for the GPU to leave a slot
    uint64_t gpu_wait_ns = 0;
};

// The log's line for those counts: what `frames` frames between `before` and `now` hold, a frame.
std::string rows_line(const RecorderStats& now, const RecorderStats& before, uint64_t frames);

// A creation's data on its way to the render thread: copied into a staging block (any thread). `shared`, if not null: the
// block is given a second owner (Staging::share) and returned in it, for the scan thread; null there where the block
// cannot be shared. Null when there is no staging memory.
void* stage_texture(Staging& staging, const gpu::TextureDesc& desc, const gpu::SubData* initial, void** shared);
// The vertices, then the indices.
void* stage_geometry(Staging& staging, const float* vertices, UINT stride, UINT vertex_count, const uint32_t* indices,
                     UINT index_count, void** shared);

// The sampler generation of the white stand-in (Backend), whose bytes never change.
constexpr uint32_t kStandInSamplerGeneration = ~0u;

// What the device knows about a draw beyond gpu::Draw.
struct DrawInfo {
    DrawInfo() = default;
    // Everything as the draw says it, and no generation known.
    explicit DrawInfo(const gpu::Draw& d) {
        for (int i = 0; i < 4; i++) {
            textures[i] = d.textures[i];
            samplers[i] = &d.samplers[i];
        }
    }
    // A generation names the content of a constant block: the same non-zero number again, with the same size, means the
    // same bytes, and the block already in the slot is used without looking at them. 0: unknown, copy. device.cpp
    // supplies the numbers (device_patches.py).
    uint32_t vertex_generation = 0, pixel_generation = 0;
    // And of the view (viewport and scissor), the fixed state (all of state but its topology, and the blend factor) and
    // each sampler in samplers[]: the same non-zero number again means the same bytes, which the draw record's writer
    // then does not compare with what it sent (M49, JET2_M49_RECORD). 0: unknown, compare.
    uint32_t view_generation = 0, state_generation = 0, sampler_generation[4] = {};
    // The uniform buffer the program reads (objects.h Shader::buffer_bytes): the block is at least this large, zero
    // past the draw's constants.
    uint32_t vertex_buffer_bytes = 0, pixel_buffer_bytes = 0;
    // The rows of the vertex program's buffer the draw reads (constant_plan.h): only they are written into its block.
    // Null: every row. None may lie past vertex_buffer_bytes. Valid during submit.
    const RowSet* vertex_rows = nullptr;
    // The same rows made into spans once (constant_rows.h row_spans, M49), by whoever made the set. Null: the recorder
    // walks vertex_rows. Valid during submit.
    const RowSpans* vertex_spans = nullptr;
    bool whole_palette = false;   // vertex_rows holds all of c[] for want of a narrower set: counted
    bool check_rows = false;      // the row check: a block with the other rows NaN, and a second, whole one
    bool samples_target = false;  // a texture of the draw is drawn to: the sink may begin a scene for this draw
    // The vertex program takes its diffuse alpha from the constants: what they say, for the decisions (records.h).
    bool vertex_alpha_given = false;
    VertexAlphaFacts vertex_alpha{};
    bool without_blur = false;                  // DrawRecord::without_blur
    bool without_scale = false;                 // DrawRecord::without_scale
    bool blend_off = false;                     // DrawRecord::blend_off
    bool blend_off_by_region = false;           // DrawRecord::blend_off_by_region
    uint8_t alpha = 0;                          // DrawRecord::alpha
    // Kept geometry that is not drawn whole (run_pass.h): the ranges drawn, behind the list's head; else null. Valid
    // during submit.
    const RunList* runs = nullptr;
    gpu::Texture* textures[4] = {};             // instead of the draw's (white stand-ins)
    const gpu::Sampler* samplers[4] = {};       // for each texture that is set; valid during submit
};

// The two row copies of JET2_M49_ROW_SPANS (constant_rows.h) against write_rows of the same whole lines, in cached
// memory with guard bytes on both sides. Their loop is the Vita's assembly (copy_lines), which no PC test runs and which
// JET2_GXM_ROWS=check does not reach (a checked draw is written row by row), so a boot runs this once and logs it
// (gpu_gxm.cpp), before any draw is recorded. After a failure the Recorder walks the rows, as with the switch off, until
// a check passes. The copies are arguments for the tests.
struct RowCopies {
    uint32_t (*spans)(uint8_t*, const void*, uint32_t, const RowSpans&, uint32_t) = write_spans;
    uint32_t (*lines)(uint8_t*, const void*, uint32_t, uint64_t, uint32_t) = write_lines;
};
struct RowCheck {
    uint32_t cases = 0, failures = 0;
};
RowCheck check_row_copies(const RowCopies& copies = RowCopies());
bool row_spans_usable();   // no check has failed since the last that passed

class Recorder {
public:
    // `progress` is the render thread's report of finished frames, which frees the slots for reuse.
    Recorder(Ring& ring, jet2gxm::FrameSlots& slots, Staging& staging, GpuProgress& progress);

    // False (and nothing recorded) when there is no staging memory: the device then fails the creation.
    // `shared`, if not null: the staging block is given a second owner (Staging::share) and returned in it, for the scan
    // thread; null there where there is no block or it cannot be shared.
    bool create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, const gpu::SubData* initial,
                        void** shared = nullptr);
    // The record of a creation whose data is staged (stage_texture); null: no data.
    void record_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* staged);
    void release_texture(gpu::Texture* texture);  // null is ignored, as gpu.h's Release (all three)
    void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count);
    void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s);
    void copy(gpu::Texture* to, gpu::Texture* from);
    // Waits for the render thread to have read the pixels.
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height);
    void create_shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes);
    void release_shader(gpu::Shader* shader);
    bool create_geometry(gpu::Geometry* geometry, const float* vertices, UINT stride, UINT vertex_count,
                         const uint32_t* indices, UINT index_count, void** shared = nullptr);
    void record_geometry(gpu::Geometry* geometry, void* staged, UINT stride, UINT vertex_count, UINT index_count);
    void release_geometry(gpu::Geometry* geometry);
    // False when the draw was dropped for want of room in the frame's slots. Waits for the GPU when the slot it needs
    // next is still being read.
    bool submit(const gpu::Draw& draw, const DrawInfo& info);
    bool submit(const gpu::Draw& draw) { return submit(draw, DrawInfo(draw)); }
    // The decisions are made of the records (decider.h): draw records carry what they read, and `completer` completes
    // each record before the render thread may have it.
    void use_decider(RecordCompleter& completer) { completer_ = &completer; }
    void wake() { ring_.wake(); }     // the render thread has everything recorded and is woken for it
    void drain() { ring_.drain(); }   // and has played it
    // What a texture's scan found, for the census (after its creation's record, before its release's).
    void texture_scanned(gpu::Texture* texture, const TextureFacts& facts);
    // The counts of Sink::cells_held, for the next end_frame.
    void set_cells_held(uint32_t meshes, uint32_t bytes) {
        cells_meshes_ = meshes;
        cells_bytes_ = bytes;
    }
    // A draw of `indices` indices that was not submitted because it draws nothing: counted into the frame's end record.
    void leave_out(uint32_t indices) {
        ++left_out_draws_;
        left_out_indices_ += indices;
    }
    void end_frame(gpu::Texture* back, UINT width, UINT height);
    // Ends the frame; waits while the render thread is still on the frame before.
    void present();
    void set_vsync(bool on);
    // Records the last record and waits until the sink has shut down; the render thread then returns from run().
    void shutdown();

    uint32_t frame() const { return frame_; }
    // The frame whose completion makes a release recorded now safe: no draw recorded so far is read later than it.
    uint32_t release_frame() const { return frame_ + (ended_ ? 1u : 0u); }
    RecorderStats stats() const {
        RecorderStats stats = stats_;
        stats.slot_overflows = slots_.stats().spilled_slots;
        return stats;
    }

private:
    // The last constant block written to the slot for one stage, to use again while its generation stands.
    struct LastConstants {
        const uint8_t* at = nullptr;  // in the slot; null: nothing to reuse
        uint32_t generation = 0;
        uint32_t bytes = 0;           // the draw's constants in it
        uint32_t block_bytes = 0;     // and the zero-filled size
    };
    // Which rows of the last vertex block are written.
    struct HeldRows {
        RowSet rows;          // unless all
        bool all = true;
        uint32_t scene = 0;   // scene_ when the block was taken
        // A block written from a draw's spans holds whole lines, clipped to its own rows: its lines stand here in place
        // of `rows` (M49, JET2_M49_ROW_SPANS).
        bool by_lines = false;
        uint64_t lines = 0;
        uint32_t block_rows = 0;
    };

    // What submit has worked out of a draw, for its record.
    struct DrawValues {
        bool index32, strip;
        uint32_t index_count, vertex_size, pixel_size;
        const uint8_t *vertices, *indices, *vertex_constants, *pixel_constants, *whole_constants;
    };
    RecordHeader* write_draw(const gpu::Draw& draw, const DrawInfo& info, const DrawValues& values);
    template <class Record>
    Record* write(RecordType type, uint32_t bytes = sizeof(Record));
    // Commits a record the decisions look at, after completing it.
    void finish(RecordHeader* record) {
        if (completer_) completer_->complete(record);
        ring_.commit();
    }
    // The slot's copy of one stage's constants, if it serves this draw; else null. `size` receives the uniform
    // buffer's size: 0 when the draw needs none.
    static const uint8_t* reusable(const LastConstants& last, const void* constants, uint32_t bytes,
                                   uint32_t generation, uint32_t buffer_bytes, uint32_t& size);
    static void write_constants(LastConstants& last, uint8_t* to, const void* constants, uint32_t bytes,
                                uint32_t generation, uint32_t size);
    // A block of `size` bytes can be written row by row: whole rows, no more of them than a RowSet holds.
    static bool by_rows(uint32_t size) { return size % kRowBytes == 0 && size <= kMaxRows * kRowBytes; }
    // The check's two blocks at `to` (aligned(size) bytes each); the second's address.
    const uint8_t* write_checked(uint8_t* to, const gpu::Draw& draw, const RowSet& rows, uint32_t size);
    // Called for every record that can end the render thread's scene (gxm_sink.cpp).
    void scene_may_end() { scene_++; }
    // The counts of JET2_M49_COUNT for one draw. Out of line: a counting run's alone.
    void count_rows(const gpu::Draw& draw, const DrawInfo& info, bool new_block, bool top_up);
    // Bytes of the current frame's slot, waiting for the GPU if need be; null if the slots can never hold them.
    uint8_t* allocate(uint32_t bytes, uint32_t alignment);
    void wait_for_gpu(uint32_t frame);

    Ring& ring_;
    jet2gxm::FrameSlots& slots_;
    Staging& staging_;
    GpuProgress& progress_;
    RecorderStats stats_;
    const bool counting_;                          // JET2_M49_COUNT=1
    uint64_t counted_lines_ = 0;                   // of the draw before
    const gpu::Shader* counted_program_ = nullptr;
    uint32_t frame_ = 0;
    bool slot_begun_ = false;
    bool ended_ = false;  // end_frame recorded, present not yet
    uint32_t left_out_draws_ = 0, left_out_indices_ = 0;   // since the last end_frame (leave_out)
    uint32_t cells_meshes_ = 0, cells_bytes_ = 0;          // set_cells_held
    LastConstants last_vertex_constants_, last_pixel_constants_;
    // The parts of the draws' records as the player now holds them (records.h DrawParts); the player keeps them past
    // any other record and past a frame's end.
    DrawParts sent_;
    uint8_t sent_samplers_ = 0;   // the stages whose sampler sent_ holds
    // The generations (DrawInfo) of what sent_ holds; 0: unknown.
    uint32_t sent_view_generation_ = 0, sent_state_generation_ = 0, sent_sampler_generation_[4] = {};
    bool sent_any_ = false;
    RecordCompleter* completer_ = nullptr;
    bool facts_stale_ = true;   // the pixel facts of the block the draws read have not been sent
    // A block may be written only while the GPU cannot have read it, which is until its scene is handed to the GPU at
    // sceGxmEndScene (SDK reference, Graphics Internals Guide: "sceGxmEndScene() immediately builds and submits the
    // GPU job"). scene_ counts the recorder's own view of the sink's scenes, erring towards more.
    HeldRows held_;
    uint32_t scene_ = 0;
    const gpu::Texture* scene_colour_ = nullptr;
    const gpu::Texture* scene_depth_ = nullptr;
};

}  // namespace jet2::gxm
