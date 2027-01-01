// The render thread's half of the gxm renderer: decode.h's Sink played into libgxm.
//
// Per draw the device has already resolved the programs' sources, allocated textures and targets and laid out vertices,
// indices and uniform blocks in GPU memory (objects.h), so this thread opens a scene if the targets changed, and sets
// only what changed (state.h) before sceGxmDraw. Frames are numbered from 0, one a Present; the last scene of frame N
// writes N + 1 into a notification word, and the sink completes N in the device's GpuProgress once it sees that.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "draw_census.h"
#include "draw_changes.h"
#include "scene_times.h"
#include "decode.h"
#include "frame_memory.h"
#include "gpu_progress.h"
#include "present.h"
#include "programs.h"
#include "resources.h"
#include "quads.h"
#include "sink_memory.h"
#include "sink_resources.h"

namespace jet2::gxm {

struct SinkConfig {
    GxmContext* context = nullptr;
    RenderTargets* render_targets = nullptr;
    DisplayBuffer display[kDisplayBuffers];
    // Words of libgxm's notification region, zero at start: frame N writes N + 1 to word N % kNotificationWords.
    volatile uint32_t* notification_words = nullptr;
    LogFunction log = nullptr;
    void* log_context = nullptr;
    void (*presented)(uint32_t frame) = nullptr;   // called once a frame is queued for display
    const char* shot_folder = nullptr;             // where write_shot puts its files (a host0: folder reaches the PC)
    uint32_t census_seconds = 0;                   // JET2_GXM_CENSUS (draw_census.h); 0: no census
    bool changes = false;                          // JET2_GXM_CHANGES=1 (draw_changes.h)
};

// The device's side of it (render_platform.h RenderThreadSetup) and this thread's program cache.
struct SinkServices {
    jet2gxm::MemoryDevice& memory;
    Staging& staging;
    ResourceWorker& worker;     // fills textures and kept geometry
    const Bank& bank;
    ProgramCache& programs;
    GpuProgress& progress;      // told of every finished frame
    SceneTimes* times = nullptr;   // null: scenes are not timed
};

// Why a draw was not issued. Each is counted and logged; none is silent.
enum class Skip : uint8_t {
    kNoShader,      // a shader without a program in the bank
    kNoTarget,      // no usable colour or depth target
    kNoPrograms,    // the patcher refused, or a table is full
    kPoints,        // point lists: no program writes PSIZE
    kScissor,       // the scissor leaves nothing
    kNoVertices,    // a program with attributes and no vertex data
    kNoGeometry,    // kept geometry with an index naming a missing vertex
    kScratchFull,   // the frame's scratch memory is used up
    kEmpty,         // nothing to draw
    kCount
};
const char* skip_name(Skip skip);

// CPU time of this thread in one frame (from one Present to the next), in microseconds. Decoding is what is left of the
// frame after the sink's own times and the time the ring was empty: the Player's work, not measured a record at a time.
// state_us and draw_us are estimates from every kTimedDraw-th draw: reading the clock four times a draw would be a
// measurable part of what it measures.
struct FrameStats {
    uint32_t draws = 0, scenes = 0;
    uint32_t blur_draws = 0, noblur_draws = 0;   // of pixel programs that have both variants
    uint32_t noscale_draws = 0;                  // of those without blur, drawn without the texture scale
    uint32_t indices = 0, copies = 0, reads = 0;
    uint64_t state_us = 0;    // from a draw's records to its sceGxmDraw
    uint64_t draw_us = 0;     // sceGxmDraw
    uint64_t scene_us = 0;    // beginning and ending scenes, clears, copies, the picture
    uint64_t wait_us = 0;     // waiting for the GPU
    uint64_t queue_us = 0;    // waiting for room in the display queue
    uint64_t upload_us = 0;   // converting and copying textures and geometry
    uint64_t decode_us = 0;   // the ring records and anything else
    uint64_t idle_us = 0;     // asleep, the ring empty
    uint64_t wall_us = 0;     // the whole frame
    uint64_t total_us() const { return state_us + draw_us + scene_us + wait_us + queue_us + upload_us; }
    void add(const FrameStats& other);
};

struct SinkStats {
    uint32_t skipped[static_cast<int>(Skip::kCount)] = {};
    uint32_t errors = 0;            // libgxm calls that failed
    Gaps gaps;
};

class SceneTimes;

// What ProgramCache::programs_for's answer is made of, of one draw: the gpu::Shaders (their bank entries never change
// while they live), the state's bytes and the rest of the DrawSetup. A draw with the key of the last one asked for takes
// its programs.
struct ProgramsKey {
    const gpu::Shader* vertex = nullptr;
    const gpu::Shader* pixel = nullptr;
    const jet2gxm::VertexLayout* layout = nullptr;
    uint32_t form = 0;        // stride (16 bits), index32, without_blur, without_test, without_scale, target, samples
    uint32_t state[6] = {};   // gpu::State's bytes, its blending off where the draw's is
    bool operator==(const ProgramsKey& other) const {
        uint32_t differ = 0;
        for (int i = 0; i < 6; ++i) differ |= state[i] ^ other.state[i];
        return vertex == other.vertex && pixel == other.pixel && layout == other.layout && form == other.form &&
               differ == 0;
    }
};

class GxmSink : public Sink {
public:
    static constexpr uint32_t kNotificationWords = 4;
    static constexpr uint32_t kLogFrames = 300;
    static constexpr uint32_t kTimedDraw = 16;
    // Scenes a frame a render target is prepared for (SceGxmRenderTargetParams::scenesPerFrame, guide 3.4).
    static constexpr uint32_t kScenesPerTarget = 4;

    GxmSink(const SinkConfig& config, const SinkServices& services);
    bool init(std::string& err);

    void create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* data) override;
    void release_texture(gpu::Texture* texture) override;
    void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, uint32_t count) override;
    void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override;
    void copy(gpu::Texture* to, gpu::Texture* from) override;
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) override;
    void create_shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) override;
    void release_shader(gpu::Shader* shader) override;
    void create_geometry(gpu::Geometry* geometry, const float* vertices, uint32_t stride, uint32_t vertex_count,
                         const uint32_t* indices, uint32_t index_count, void* block) override;
    void release_geometry(gpu::Geometry* geometry) override;
    void draw(const SinkDraw& draw) override;
    void left_out(uint32_t draws, uint32_t indices) override;
    void texture_scanned(gpu::Texture* texture, const TextureFacts& facts) override;
    void cells_held(uint32_t meshes, uint32_t bytes) override {
        cells_held_ = meshes;
        cells_held_bytes_ = bytes;
    }
    void end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) override;
    void present(uint32_t frame) override;
    void set_vsync(bool on) override;
    void keep_alpha_test(bool keep) override;
    void use_whole_constants(bool use) override;
    void use_whole_meshes(bool use) override;
    void use_reference_programs(bool use) override;
    void write_shot(uint32_t frame, const char* name) override;
    void shutdown() override;

    // Reports the presented frames the GPU has finished, without waiting; true while some presented frame is not.
    bool report_finished_frames();
    // Time the thread spent with nothing to do.
    void add_idle(uint64_t us) { current_frame_.idle_us += us; }

    const SinkStats& stats() const { return stats_; }
    const FrameStats& last_frame() const { return last_frame_; }
    size_t live_textures() const { return textures_.live(); }
    // Draws that took the programs of the one before without asking the cache, since the start.
    uint32_t programs_kept() const { return programs_kept_; }

private:
    // What a draw's geometry comes to.
    struct Stream {
        const uint8_t* vertices = nullptr;
        const void* indices = nullptr;
        uint32_t index_count = 0, stride = 0, vertex_count = 0;
        const jet2gxm::VertexLayout* layout = nullptr;   // of a kept mesh stored packed
        bool index32 = false;
    };

    bool submit(const SinkDraw& draw, bool timed);
    bool skip(Skip reason);
    bool resolve_stream(const SinkDraw& draw, Stream& out);
    bool expand_strip(Stream& stream);
    void bind_textures(const SinkDraw& draw, const DrawPrograms& programs, TextureEntry* const (&textures)[4]);
    // The programs for a draw of `setup` and whether its fragment program need not run; false: skip the draw. `same`:
    // they are made of what the last draw's were.
    bool find_programs(const SinkDraw& draw, const DrawSetup& setup, const DrawPrograms*& programs, bool& colour_off,
                       bool& same);

    // The sampled texture's memory is written before anything reads it (resources.h).
    void wait_converted(TextureEntry& entry);

    // Scenes.
    bool ensure_scene(TextureEntry* colour, TextureEntry* depth);
    bool begin_scene(TextureEntry* colour, TextureEntry* depth);
    void end_scene(const Notification* own_fragment = nullptr);

    // The picture: the back buffer shown 1:1, which a frame that clears it whole draws straight into a display buffer.
    struct PictureView {
        const TextureWords* words;
        uint32_t identity;
        TextureShapeFacts facts;
    };
    // The texture that shows an entry's pixels: a display buffer's when the picture lives there.
    PictureView view_of(const TextureEntry& entry) const;
    // Draws a view over the whole open scene, pixel for pixel.
    void blit_whole(const PictureView& view);
    // Gives the picture's own memory its pixels back, when a display buffer holds them.
    void return_to_memory();
    // The scene that draws a picture into the display buffer (black around a smaller one), carrying `done`.
    bool draw_display_scene(TextureEntry* picture, uint32_t width, uint32_t height, const Notification& done);
    // The second drawing of a shot starts from what the first one started from.
    void rewind_to_frame_start();
    // Draws a target's pending clear, so that it can be sampled, copied or read.
    void materialise(TextureEntry& target);
    void quad_clear(const QuadRect& rect, const ClearValues& values);

    // Frames.
    void close_frame();
    void finish_scene(const Notification* own_fragment);   // sceGxmEndScene, timed
    void report_times();
    // while a census frame is drawn
    void count_draw(const SinkDraw& draw, uint32_t vertices, uint32_t indices, bool fragment_off, bool vertex_trimmed);
    void complete_finished_frames();
    void wait_for_frame(uint32_t frame);
    void report(uint32_t frame);
    bool make_render_targets(uint8_t samples);
    // The render target of a size and mode, for a scene that begins now. Null: it cannot be made.
    RenderTarget* target_of(uint32_t width, uint32_t height, uint8_t samples);
    // Gives the colour surface of the scene about to begin the scale its mode needs.
    void scale_for(ColourSurface* surface, bool multisampled);
    void check(int result);
    void count_reference_draw(DrawSetup setup, const DrawPrograms& taken, const SinkDraw& draw);

    SinkConfig config_;
    Staging& staging_;
    SceneTimes* times_;
    SceneInfo scene_info_;
    uint32_t scene_place_ = 0;
    bool keep_alpha_test_ = false;
    bool whole_constants_ = false;   // the row check's second drawing (SinkDraw::vertex_constants_whole)
    bool whole_meshes_ = false;      // the runs check's second drawing (SinkDraw::ranges)
    bool reference_programs_ = false;  // the frame compare's second drawing (ShotCompare)
    // of that drawing: its draws, and those that took another program than the first drawing's
    uint32_t reference_draws_ = 0, reference_draws_changed_ = 0;
    DrawCensus census_;
    // The kept geometries with triangle cells, and their cells' bytes, by their create and release records (census).
    uint32_t cells_held_ = 0, cells_held_bytes_ = 0;
    bool census_frame_ = false;
    uint64_t census_at_us_ = 0;
    uint64_t times_logged_us_ = 0;
    ResourceWorker& worker_;
    ProgramCache& programs_;
    GpuProgress& progress_;
    SinkMemory memory_;
    TextureRecords textures_;
    SpareDepth spare_depth_;
    DrawState state_;
    Bindings bindings_;
    Quads quads_;
    Scenes scenes_;
    Presenter presenter_;

    TextureEntry* colour_ = nullptr;   // of the open scene
    TextureEntry* depth_ = nullptr;
    uint32_t width_ = 0, height_ = 0;  // of the open scene
    uint8_t samples_ = 1;              // of the open scene

    uint8_t made_for_ = 1;             // the samples make_render_targets last made targets for
    // msaa.h msaa_wanted(), which may turn at any moment: read once a frame so that all the frame's scenes are drawn
    // the same way.
    bool msaa_frame_ = true;

    TextureEntry* picture_ = nullptr;   // the back buffer shown 1:1 by the last end_frame, or null
    int32_t home_ = -1;                 // the display buffer that holds its pixels; -1: its own memory does
    bool picture_used_ = false;         // this frame has begun a scene of it
    bool in_place_ = false;             // this frame draws it into the display buffer
    // picture_ and home_ as the frame began, for the second drawing of a shot.
    TextureEntry* frame_start_picture_ = nullptr;
    int32_t frame_start_home_ = -1;
    TextureWords display_words_[kDisplayBuffers] = {};

    uint32_t frame_ = 0;               // the frame being recorded; Present moves on
    uint32_t next_to_complete_ = 0;    // the oldest frame not yet seen complete
    // The frame whose end last went to the GPU with each notification word.
    uint32_t ended_[kNotificationWords] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};

    // The last draw's programs and what they are made of (find_programs); key_.vertex null: none.
    ProgramsKey key_;
    DrawPrograms programs_of_key_, programs_of_reference_;
    bool colour_off_of_key_ = false;
    uint32_t programs_kept_ = 0;
    DrawChanges changes_;

    SinkStats stats_;
    FrameStats current_frame_, last_frame_;
    // The frame's draw records and the timed ones among them.
    uint32_t draw_records_ = 0, timed_records_ = 0;
    uint64_t frame_start_us_ = 0;
    FrameStats window_;   // summed since the last log line
};

}  // namespace jet2::gxm
