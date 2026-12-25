// The consumer's side, on the render thread: Player reads records and calls a Sink, which the libgxm device
// implements. Every pointer a Sink is given is valid only during the call, except the frame slot's (until the frame's
// GPU work ends) and staging blocks (until the sink releases them).
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "gpu.h"
#include "records.h"
#include "ring.h"
#include "texture_facts.h"

namespace jet2::gxm {

// One draw, in the terms of the libgxm calls (SDK reference, Graphics Internals Guide 4.7-4.11).
//
// - vertex_constants and pixel_constants are addresses in the frame slot, for sceGxmSetVertexUniformBuffer and
//   sceGxmSetFragmentUniformBuffer (or the DefaultUniformBuffer setters, which are not sticky: set again after a
//   program change or a new scene). The same address as the draw before means the same bytes.
// - vertices: sceGxmSetVertexStream; stride and index32 are part of the vertex program (SceGxmVertexStream).
// - indices, index32, index_count: sceGxmDraw. With geometry, indices is null and the device draws the geometry's own
//   indices, in its own format and count (as gpu_vulkan.cpp's Submit).
// - textures and samplers: the device's SceGxmTexture with these sampler fields, for sceGxmSetFragmentTexture, which
//   copies the control words.
struct SinkDraw {
    gpu::Texture* colour;
    gpu::Texture* depth;                    // or null
    gpu::Texture* textures[4];              // or null
    const gpu::Sampler* samplers[4];        // null where textures[i] is
    gpu::Shader* vertex_shader;
    gpu::Shader* pixel_shader;
    gpu::Geometry* geometry;                // or null
    const uint8_t* vertices;                // or null
    uint32_t stride, vertex_count;
    const void* indices;                    // 16-bit, or 32-bit with index32; or null
    uint32_t index_count;
    bool index32;
    const uint8_t* vertex_constants;        // or null
    const uint8_t* vertex_constants_whole;  // the row check's second block, every row written; else null
    uint32_t vertex_constant_bytes;
    const uint8_t* pixel_constants;         // or null
    uint32_t pixel_constant_bytes;
    const float* viewport;                  // 4: x, y, width, height
    const RECT* scissor;
    const gpu::State* state;                // a kept geometry may still be TOPOLOGY_LINE_STRIP: the device expands it
    const float* blend_factor;              // 4
    uint8_t stencil_ref;
    // DrawSetup::without_blur for the program cache (programs.h).
    bool without_blur;
    bool without_scale;   // DrawSetup::without_scale
    bool blend_off;   // DrawRecord::blend_off
    bool blend_off_by_region;   // DrawRecord::blend_off_by_region
    uint8_t alpha;   // jet2::gxm::AlphaDecision (alpha.h)
    // Of kept geometry, when its runs were tested (run_pass.h): only these indices may show and are drawn, none
    // when range_count is 0. Null: the whole mesh.
    const DrawRange* ranges;
    uint32_t range_count;
};

// What each --shot-frames frame is drawn twice for, or kNone: once. kAlphaRules: the second drawing keeps the alpha
// test (JET2_GXM_DISCARD=check). kReferencePrograms: the second drawing takes the reference bank's programs
// (JET2_REFERENCE_BANK). kConstantRows: nothing else changes (JET2_GXM_ROWS=check).
// kRuns: the second drawing draws whole meshes (JET2_GXM_RUNS=check). Every second drawing also takes the
// whole vertex blocks of the row check, where the recorder made them.
enum class ShotCompare : uint8_t { kNone, kAlphaRules, kReferencePrograms, kConstantRows, kRuns };

// The frames of a list as JET2_SHOT_FRAMES holds them, "N,M"; none for null. Reading stops at anything else.
std::vector<uint32_t> frames_named(const char* list);

// A release reaches the sink in record order, but the GPU may still be reading what earlier draws used: memory is
// unmapped or freed only after the notifications of the frames that used it (SDK reference, Graphics Internals Guide
// 3.10).
class Sink {
public:
    virtual ~Sink() = default;
    // data: a staging block of texture_data_bytes(desc) bytes (texture_data.h), or null. Released by the sink (or by
    // the worker it hands it to) with Staging::release.
    virtual void create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* data) = 0;
    virtual void release_texture(gpu::Texture* texture) = 0;
    // rects null: all of it.
    virtual void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, uint32_t count) = 0;
    virtual void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) = 0;
    virtual void copy(gpu::Texture* to, gpu::Texture* from) = 0;
    // Waits for the GPU. BGRA, top row first.
    virtual bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) = 0;
    virtual void create_shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) = 0;
    virtual void release_shader(gpu::Shader* shader) = 0;
    // vertices (stride * vertex_count bytes) and indices lie in `block`, a staging block the sink releases.
    virtual void create_geometry(gpu::Geometry* geometry, const float* vertices, uint32_t stride, uint32_t vertex_count,
                                 const uint32_t* indices, uint32_t index_count, void* block) = 0;
    virtual void release_geometry(gpu::Geometry* geometry) = 0;
    virtual void draw(const SinkDraw& draw) = 0;
    // The draws of the frame about to end that the device left out, for the census (AlphaDecision::kDrawsNothing).
    virtual void left_out(uint32_t draws, uint32_t indices) { (void)draws, (void)indices; }
    // What a texture's scan found, for the census; recorded only while the census is wanted.
    virtual void texture_scanned(gpu::Texture* texture, const TextureFacts& facts) { (void)texture, (void)facts; }
    // The kept meshes that hold triangle cells (region.h) and the bytes of their cells, at the frame's end, for the
    // census.
    virtual void cells_held(uint32_t meshes, uint32_t bytes) { (void)meshes, (void)bytes; }
    // `frame` counts Presents from 0, as FrameSlots::begin's: the GPU's end of this frame frees its slot.
    virtual void end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) = 0;
    virtual void present(uint32_t frame) = 0;
    virtual void set_vsync(bool on) = 0;
    virtual void shutdown() = 0;  // the last call: wait for the GPU and free everything
    // Frame shots (--shot-frames): draw with every program's alpha test, or with the reference bank's programs, while
    // set, and write what end_frame last drew into the display buffer to a file named for the frame.
    virtual void keep_alpha_test(bool keep) { (void)keep; }
    // For the second drawing of a shot: draw with DrawRecord's whole vertex block where it has one (the row check).
    virtual void use_whole_constants(bool use) { (void)use; }
    // For the second drawing of a shot: draw whole meshes, whatever SinkDraw::ranges say (the runs check).
    virtual void use_whole_meshes(bool use) { (void)use; }
    virtual void use_reference_programs(bool use) { (void)use; }
    virtual void write_shot(uint32_t frame, const char* name) { (void)frame, (void)name; }
};

class Player {
public:
    Player(Ring& ring, Sink& sink) : ring_(ring), sink_(sink) {}

    // Frames (counted as frame()) to write shots of. With a comparison, each is drawn twice over from the same records
    // and written as two pictures, which then differ only by what the second drawing changed: "rules" and "keep" for
    // the alpha rules, "new" and "reference" for the program sets, "rows" and "whole" for the constant rows, "cut" and
    // "whole" for the triangle runs left out. Alone it is "shot".
    void set_shots(std::vector<uint32_t> frames, ShotCompare compare) {
        shots_ = std::move(frames);
        compare_ = compare;
    }

    // Plays one record; false when there is none.
    bool step();
    // Plays records, sleeping while there are none, until the shutdown record.
    void run();
    bool stopped() const { return stopped_; }
    uint32_t frame() const { return frame_; }

private:
    void draw(const DrawRecord& record);
    void play(const RecordHeader* header);
    bool shooting() const;
    static std::unique_ptr<uint64_t[]> copy_of(const RecordHeader* header);
    void shoot(const RecordHeader* end_frame);

    std::vector<uint32_t> shots_;
    ShotCompare compare_ = ShotCompare::kNone;
    // of the frame being shot: its drawing records, and its releases, held until it has been drawn again
    std::vector<std::unique_ptr<uint64_t[]>> replay_, releases_;

    // The parts of the last draw record, for those that leave them out (records.h DrawParts), and what they were
    // before the first record kept of a shot frame.
    DrawParts state_, shot_start_;

    Ring& ring_;
    Sink& sink_;
    uint32_t frame_ = 0;
    bool stopped_ = false;
};

}  // namespace jet2::gxm
