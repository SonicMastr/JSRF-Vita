#pragma once
// rhi: the render interface (umbrella spec §9.1, D5). A frame is recorded as a FrameList on the game's thread, handed
// over through a FrameQueue, and executed by a Backend on the render thread (spec M3a-D2). M3a recorded passes and
// clears; M3b adds textures, an arena for bulk data, clears inside a pass and self-describing draws (spec M3b §4.2,
// plan ruling R1).
#include <cstddef>
#include <cstdint>
#include <deque>
#include <set>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "rhi/draw_types.h"

struct xplat_mutex;
struct xplat_cond;
struct xplat_window;

namespace rhi {

// What a clear writes. rgba is linear 0..1; z is the depth clear value and s the stencil value. A pass begins with
// one (begin_pass); a Clear command inside a pass is another (spec M3b §4.2).
struct ClearOp {
    bool color = false;
    float rgba[4] = {0, 0, 0, 1};
    bool depth = false;
    float z = 1.0f;
    bool stencil = false;
    uint8_t s = 0;
};

// Where a pass draws (spec M8-D3): the back buffer (color 0), or a color target texture with an optional depth target
// texture of the same size. Target::Backbuffer is the default.
struct Target {
    TextureId color = 0;
    TextureId depth = 0;
    static const Target Backbuffer;
    bool operator==(const Target& other) const { return color == other.color && depth == other.depth; }
    bool operator!=(const Target& other) const { return !(*this == other); }
};
inline const Target Target::Backbuffer{};

enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present,
                               CreateTexture, UpdateTexture, DestroyTexture, Clear, Draw };

// The records of the texture commands.
struct TextureCreate {
    TextureId id = 0;
    TextureDesc desc;
};
struct TextureUpdate {
    TextureId id = 0;
    uint32_t mip = 0;
    ArenaRange data;              // whole level, tightly packed; range in pixels when owned, otherwise frame arena
    // M15 memory note: immutable snapshots survive queue drops without copying a texture burst between arenas.
    std::shared_ptr<const std::vector<uint8_t>> pixels{};
};

// How much a frame that absorbs a dropped frame may grow (FrameList::absorb_resources). The limits are totals the
// receiving frame may reach, so a frame that is already full absorbs only what needs no room.
struct AbsorbLimits {
    size_t arena_bytes = SIZE_MAX;   // arena bytes (the FrameQueue passes the arena's capacity, so it never regrows)
    size_t draws = SIZE_MAX;         // draw records (likewise the draw vector's capacity)
};
// What absorb_resources did with the dropped frame's passes on target textures.
struct AbsorbResult {
    uint32_t passes_moved = 0;
    uint32_t passes_discarded = 0;   // not moved, for want of room under the limits
    uint64_t bytes_moved = 0;        // arena bytes of the moved passes' draws
    uint64_t bytes_discarded = 0;
};

// Storage a recording's arena may be bound to instead of a heap vector (spec M17-D5a): on the PS Vita every recording's
// arena is a memblock the host allocated at boot and never frees, which the gxm renderer maps and reads in place.
// `bytes` is the arena's capacity; the `guard_bytes` after it belong to the block but never to the arena (the GPU's
// overfetch guard: the SGX may read up to 3 bytes past an attribute, M17-D5). The FrameQueue lends each block to
// exactly one recording (FrameReservation::blocks).
struct ArenaBlock {
    uint8_t* data = nullptr;
    size_t bytes = 0;
    size_t guard_bytes = 0;
};

// A read-only view of a frame's arena (FrameList::arena()): the members its readers use. A vector converts to one, so
// code that holds its bytes in a vector (texture uploads in tests, the certificate's tests) passes it directly.
class ArenaView {
public:
    ArenaView() = default;
    ArenaView(const uint8_t* data, size_t size, size_t capacity, size_t max_size)
        : data_(data), size_(size), capacity_(capacity), max_size_(max_size) {}
    ArenaView(const std::vector<uint8_t>& bytes)   // NOLINT(google-explicit-constructor): a vector is an arena
        : ArenaView(bytes.data(), bytes.size(), bytes.capacity(), bytes.max_size()) {}
    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }
    size_t capacity() const { return capacity_; }
    bool empty() const { return size_ == 0; }
    size_t max_size() const { return max_size_; }
    const uint8_t* begin() const { return data_; }
    const uint8_t* end() const { return data_ + size_; }
    const uint8_t& operator[](size_t i) const { return data_[i]; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0, capacity_ = 0, max_size_ = 0;
};

namespace detail {
// The storage behind FrameList's arena: a heap vector, or a lent ArenaBlock (spec M17-D5a item 2). Moving a recording
// moves its block with it; copying one copies its bytes into a heap vector, so a block is never shared by two
// recordings. FrameList's own copy and move are then the default ones.
class FrameArena {
public:
    FrameArena() = default;
    FrameArena(const FrameArena& other);
    FrameArena& operator=(const FrameArena& other);
    FrameArena(FrameArena&& other) noexcept;
    FrameArena& operator=(FrameArena&& other) noexcept;
    ~FrameArena() = default;   // a block is lent, never owned: nothing to free but the heap vector

    bool in_block() const { return block_.data != nullptr && !spilled_; }
    const uint8_t* data() const { return in_block() ? block_.data : heap_.data(); }
    uint8_t* data() { return in_block() ? block_.data : heap_.data(); }
    size_t size() const { return in_block() ? block_size_ : heap_.size(); }
    size_t capacity() const { return in_block() ? block_.bytes : heap_.capacity(); }
    size_t max_size() const { return heap_.max_size(); }
    const ArenaBlock& block() const { return block_; }
    bool spilled() const { return spilled_; }

    // Binds an arena that holds no bytes to `block`, freeing any heap capacity it had. Throws std::logic_error when
    // the arena holds bytes.
    void bind(const ArenaBlock& block);
    // Drops the bytes. A heap arena keeps its capacity; a bound one returns to its block and frees a spill's vector.
    void clear();
    // A heap arena makes room for `bytes` (detail::reserve_frame_arena's MiB classes); a bound arena ignores it.
    void reserve(size_t bytes);
    // Makes the arena `offset + size` bytes long (offset >= size(); the caller checked the sum) and returns the new
    // range's start. The bytes between the old end and `offset` are alignment padding. On the heap the padding is
    // zeroed, and the range is copied from `source`, or zeroed when `source` is null. In a block the padding is left as
    // it was and the range is written only from `source`. A range that would end past the block spills first: the
    // arena moves to a heap vector holding a copy of the bytes recorded so far, and stays there until clear().
    uint8_t* extend(size_t offset, size_t size, const void* source);

private:
    void spill(size_t needed);

    std::vector<uint8_t> heap_;   // the arena when unbound or spilled
    ArenaBlock block_;            // the lent block; data == nullptr when unbound
    size_t block_size_ = 0;       // bytes recorded in the block while it is the arena
    bool spilled_ = false;        // the frame outgrew the block: heap_ is the arena until clear()
};
}  // namespace detail

// One frame's commands, in order. Arguments live in side vectors so the command list itself stays a flat sequence:
// the i-th command of a kind uses the i-th record of that kind (the i-th BeginPass the i-th pass, the i-th Draw
// draws()[i], and so on).
class FrameList {
public:
    // Discard commands and data, retaining vector capacity for another recording. A recording bound to a block keeps
    // the block (bind_block) and lets go of a spill's heap vector.
    void reset();
    void begin_frame(uint64_t frame_number);
    void begin_pass(Target target, const ClearOp& clear);
    void end_pass();
    void present();

    // Copies `size` bytes into the arena, starting at a 4-byte boundary, and returns where they went. size 0 records
    // nothing and returns an empty range. The padding before a range is zeroed on the heap and left as it was in a
    // block (bind_block).
    ArenaRange append(const void* bytes, size_t size);
    // Reserves `size` bytes in the arena, placed as append places them, for the caller to fill in place through
    // arena_bytes() (xd3d8 writes interpreted vertices straight there, with no copy in between; spec M3b §4.5 "Cost").
    // Their contents are unspecified until written: zero on the heap, untouched in a block (spec M17-D5a: every caller
    // fills its range, and zeroing uncached memory first would cost 6.8 ms a heavy frame). The pointer stays valid until
    // the next append or allocate, which may move the arena. size 0 reserves nothing and returns an empty range.
    ArenaRange allocate(size_t size);
    uint8_t* arena_bytes(ArenaRange range) { return arena_.data() + range.offset; }
    // A range's bytes: in the arena, or where a resident range names them (spec M18-D4.11). Valid until the next
    // append or allocate for an arena range.
    const uint8_t* bytes(ArenaRange range) const { return range.resident ? range.resident : arena_.data() + range.offset; }
    // Whether the range lies inside this frame's arena, or inside the registered resident memory for a resident one.
    bool holds(ArenaRange range) const;
    // Spec M18-D4.11, the freeze: every draw already recorded whose resident vertex run lies inside [span, span + size)
    // gets an arena copy of its bytes from `copy`, which holds the span's `size` bytes as they were before the game
    // wrote them; the draw then names the copy. Returns how many draws moved.
    size_t repoint_resident(const uint8_t* span, size_t size, const uint8_t* copy);
    // Makes room for `arena_bytes` of arena and `draw_count` draws without recording anything, so a frame about as
    // large as the last one fills it without regrowing (xd3d8 passes the previous frame's sizes; spec M3b §4.5
    // "Cost"). A hint only: more data still fits. A recording bound to a block never reserves arena: the block is
    // its arena.
    void reserve(size_t arena_bytes, size_t draw_count);
    // Spec M17-D5a: makes `block` this recording's arena (the FrameQueue lends it: FrameReservation::blocks). The
    // recording must hold no arena bytes (std::logic_error otherwise). A frame that would outgrow the block continues
    // in a heap vector holding a copy of what it recorded (outgrew_block() is then true until reset()).
    void bind_block(const ArenaBlock& block);
    const ArenaBlock& block() const { return arena_.block(); }   // data == nullptr: not bound
    bool outgrew_block() const { return arena_.spilled(); }
    void create_texture(TextureId id, const TextureDesc& desc);
    void update_texture(TextureId id, uint32_t mip, ArenaRange data);   // one whole mip level, tightly packed
    // Copies a whole mip into separately owned storage, leaving the vertex/index arena small.
    void update_texture(TextureId id, uint32_t mip, const void* bytes, size_t size);
    // Uploads a whole mip from `pixels`, shared rather than copied: a replay restores a recording's sampled levels before
    // the frame and before each cut of it from one set of buffers (host_native/frame_replay.cpp).
    void update_texture(TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels);
    const uint8_t* texture_bytes(const TextureUpdate& update) const;
    void destroy_texture(TextureId id);
    void clear(const ClearOp& op);                                     // inside a pass
    void draw(const DrawCall& call);                                   // inside a pass
    // The same, with the largest index value among the draw's indices, which its producer knows as it writes them (the
    // recorder rebases or copies every index): validate then compares that one value with the draw's vertex count instead
    // of reading every index back from the arena, uncached memory on the Vita (the Razor capture of heavy: the index
    // scan was 6.5% of all samples). kLargestIndexUnknown, or the one-argument draw, leaves validate to scan.
    static constexpr uint32_t kLargestIndexUnknown = UINT32_MAX;
    void draw(const DrawCall& call, uint32_t largest_index);
    // The same for a call the producer is done with: moved in, so a vertex program's VertexDrawData is not copied (an
    // atomic increment here and a decrement when the producer's call goes) and its shared_ptr just changes hands.
    void draw(DrawCall&& call, uint32_t largest_index);
    // Draw `i`'s largest index as its producer gave it, or kLargestIndexUnknown.
    uint32_t largest_index(size_t i) const { return largest_index_[i]; }
    // Plan ruling R4: the texture commands of a frame the FrameQueue dropped, with the arena bytes their updates use,
    // move to the front of this frame (right after its BeginFrame), in their order; so do its passes on target
    // textures, with their clears, draws and the draws' bytes (spec M8-D3). Its other commands are discarded.
    //
    // The texture commands (create, update, destroy) are always moved: dropping one would leave a later frame using a
    // texture the backend never saw (R4). The passes on target textures are moved only while the receiving frame stays
    // within `limits`: a frame that absorbs without end (the render thread held one frame for seconds while the game
    // went on) would otherwise regrow its arena and draw vector again and again. When the passes do not all fit, the
    // newest are kept, because they overwrite what the older ones drew, and every older pass is discarded and counted
    // (AbsorbResult, rhi::arena_stats).
    AbsorbResult absorb_resources(FrameList&& dropped, const AbsorbLimits& limits = {});

    const std::vector<Command>& commands() const { return commands_; }
    size_t pass_count() const { return passes_.size(); }
    Target pass_target(size_t pass) const { return passes_.at(pass).target; }
    const ClearOp& pass_clear(size_t pass) const { return passes_.at(pass).clear; }
    uint64_t frame_number() const { return frame_number_; }
    // Spec M18-D4.11: the oldest frame whose draws this recording holds: its own number, or a dropped frame's whose
    // passes it absorbed. The frame queue's recycled_through reads it.
    uint64_t oldest_frame() const { return oldest_frame_; }
    // The arena's bytes, wherever they live (a heap vector or a lent block). Valid until the next append, allocate or
    // reset.
    ArenaView arena() const { return ArenaView(arena_.data(), arena_.size(), arena_.capacity(), arena_.max_size()); }
    const std::vector<TextureCreate>& texture_creates() const { return texture_creates_; }
    const std::vector<TextureUpdate>& texture_updates() const { return texture_updates_; }
    const std::vector<TextureId>& texture_destroys() const { return texture_destroys_; }
    const std::vector<ClearOp>& clears() const { return clears_; }
    const std::vector<DrawCall>& draws() const { return draws_; }

private:
    struct Pass {
        Target target;
        ClearOp clear;
    };
    std::vector<Command> commands_;
    std::vector<Pass> passes_;
    uint64_t frame_number_ = 0;
    uint64_t oldest_frame_ = 0;
    detail::FrameArena arena_;
    std::vector<TextureCreate> texture_creates_;
    std::vector<TextureUpdate> texture_updates_;
    std::vector<TextureId> texture_destroys_;
    std::vector<ClearOp> clears_;
    std::vector<DrawCall> draws_;
    std::vector<uint32_t> largest_index_;   // beside draws_, one per draw (draw)
};

// The rules every backend relies on, checked within one frame. Returns "" for a valid frame, otherwise the first
// broken rule:
// - ordering: BeginFrame exactly once and first; passes neither nested nor left open; Clear and Draw only inside a
//   pass; exactly one Present, and nothing after it;
// - textures: ids are nonzero; a CreateTexture has a nonzero size and mip count; an UpdateTexture has data inside the
//   arena;
// - draws: a layout of at most 6 attributes, each inside the stride, no slot twice; vertices (and indices) inside the
//   arena; an index range of whole 16-bit values; first + count inside the indices or vertices; every index inside the
//   vertices; a count that fits the primitive (TriangleList a multiple of 3, TriangleStrip >= 3, LineList even,
//   LineStrip >= 2, PointList >= 1); a texture bound in every slot the program reads (program_reads_texture).
// What needs earlier frames (does a texture exist, does an update fit its level) is the backends' check at execute.
std::string validate(const FrameList& frame);
// "" when no draw of `frame` names resident vertices, else the error of a backend that cannot read them: the GLES2 and
// SDL GPU backends upload the arena into one buffer and bind offsets into it (spec M18-D4.11: only the gxm and null
// renderers read resident memory).
std::string refuse_resident_vertices(const FrameList& frame, const char* backend);

// A colour image read back from a backend (Backend::read_color_image): RGBA8, rows top first, tightly packed, so
// rgba.size() == width * height * 4. The back buffer's is 640x480 and a target's is its texture's size.
struct ColorImage {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

class Backend {
public:
    virtual ~Backend() = default;
    // Validates `frame`, then runs it. False (with `err` set) if it is invalid or the device failed.
    virtual bool execute(const FrameList& frame, std::string& err) = 0;
    // "null", or the GPU driver's name ("direct3d12") for the SDL GPU backend.
    virtual const char* name() const = 0;
    // M16-D3: recording keeps CPU vertices until a backend has qualified its
    // compiler/domain, program budget and owned-payload path on the driver.
    virtual bool supports_nv2a_vertices() const { return false; }
    // The native host may exit without destructing the backend. The render
    // thread reports its final counters before returning to that host.
    virtual void report_statistics() {}
    // Spec M17-D5a item 4: a backend that still reads a frame's arena after execute() returned (the gxm renderer draws
    // the vertex and index runs in place, so the GPU reads them until the vertex notification of the frame's last
    // scene) keeps the recording from being reused before then. The render loop calls these on the thread that
    // executes frames (host_common/render_loop.cpp):
    //   arena_fence()          after execute(): the fence of the frame just executed, or 0 when nothing reads its
    //                          arena any more, so the recording may be recycled at once (GLES2, null and SDL GPU always:
    //                          they copy what they need inside execute());
    //   arena_fence_passed(f)  whether the GPU is done with fence f; never waits;
    //   wait_arena_fence(f)    waits until fence f has passed. The caller passes the newest fence it holds, which is
    //                          the newest scene submitted (only execute() submits scenes; a wait names nothing older,
    //                          M17-D2). It may return early (a failed wait); the caller then asks again.
    virtual uint32_t arena_fence() { return 0; }
    virtual bool arena_fence_passed(uint32_t fence) {
        (void)fence;
        return true;
    }
    virtual void wait_arena_fence(uint32_t fence) { (void)fence; }
    // M17-D18, FrameList recording: the colour contents of the back buffer (`target` 0) or of the live colour target
    // texture `target`, as the frames executed so far left them. Called between frames by the thread that executes
    // them, and it changes no rendering state a later frame depends on. Only a backend that keeps colour it can read
    // back answers (GLES2 on the PC); the others refuse with the reason in `err`, and `image` is then untouched.
    virtual bool read_color_image(TextureId target, ColorImage& image, std::string& err) {
        (void)target; (void)image;
        err = std::string("the ") + name() + " renderer cannot read back colour";
        return false;
    }
};

namespace detail {
// The textures a backend holds across frames (libs/rhi/src/texture_table.h has the checks that use it).
struct TextureTable {
    std::unordered_map<TextureId, TextureDesc> alive;
    std::unordered_set<TextureId> destroyed;   // ids are never reused, so an id that comes back is a recorder bug
};
}  // namespace detail

// What the null backend has seen, for tests.
struct NullBackendStats {
    uint64_t frames = 0;
    uint64_t passes = 0;
    ClearOp last_clear;                 // the last pass's begin clear in the most recent frame
    std::vector<Command> last_commands;
    uint64_t draws = 0;                 // totals over every frame
    uint64_t clears = 0;                // Clear commands (not pass begins)
    uint64_t textures_alive = 0;        // created and not yet destroyed, after the most recent frame
    uint64_t texture_uploads = 0;       // UpdateTexture commands
    std::vector<DrawCall> last_draws;   // the most recent frame's draws
    std::vector<Target> last_pass_targets;   // the most recent frame's passes, in order
};

class NullBackend : public Backend {
public:
    bool execute(const FrameList& frame, std::string& err) override;
    const char* name() const override { return "null"; }
    const NullBackendStats& stats() const { return stats_; }

private:
    NullBackendStats stats_;
    detail::TextureTable textures_;
};

std::unique_ptr<NullBackend> create_null_backend();

// What the host tells a GPU backend, SDL GPU or GLES2 (spec M3b §4.7, M3b-D10).
struct GpuOptions {
    // Frame numbers (FrameList::frame_number()) whose back buffer is read back and logged. The host also lists them
    // with FrameQueue::keep (spec M5-D8), so the queue never drops one; a listed frame that is never executed anyway
    // (a queue without the list, as in tests) is probed at the next frame executed after it.
    std::vector<uint64_t> probe_frames;
    std::string probe_dir;                           // where frame_<n>.bmp files go; "" = do not save images
    std::function<void(const std::string&)> log;     // receives each probe line (the host passes its log)
    // Vita-only remaining user RAM left outside vitaGL's pools; already backed heap/guest blocks are excluded.
    // Smoke app default; native launcher sets its measured budget (M15-D4).
    uint32_t vita_free_ram_bytes = 16u << 20;
    // M16 experimental driver qualification. The production recorder keeps
    // CPU execution until intermediate-domain and complete-route checks pass.
    bool experimental_gpu_vertices = false;
    // Vita native host: cold NV2A pairs use CPU fallback and are compiled
    // before guest threads on the next launch. Tests may compile immediately.
    bool defer_vertex_compilation = false;
    // GLES2 only: the direct fragment programs' non-dependent texture reads (spec M16-D2b). Unset takes the build's
    // JSRF_GLES2_NONDEPENDENT_READS (OFF by default); hosts leave it unset, and tests set it to check both settings.
    std::optional<bool> gles2_nondependent_reads;
    // GLES2 only (--shader-identities): an existing folder that receives every program pair's cache identity, one file
    // each (gles2/shader_identity_log.h), for preparing the Vita's shader cache offline (tools/shaderseed/). "" = off.
    std::string shader_identity_dir;
    // The gxm backend only (spec M17-D22; the host's --gxm-* options, mapped by host::apply_gxm_options). Other
    // backends ignore them.
    bool gxm_strict_bank = false;          // any bank miss, patch failure or refused bank fails the run
    bool gxm_gles2_compat = false;         // developer comparison mode against GLES2 on vitaGL (M17-D1)
    bool gxm_deterministic = false;        // --deterministic: like strict, any bank miss fails the run (M17-D11)
    std::string gxm_bank_path = "ux0:data/jsrf/gxm-bank.bin";      // the offline program bank
    std::string gxm_miss_path = "ux0:data/jsrf/gxm-misses.txt";    // where bank misses are recorded
    bool gxm_quantize_lod_bias = false;    // the M17-D12 GPU levers, each off until kept
    bool gxm_half_chains = false;
    bool gxm_drop_depth_store = false;
    bool gxm_alpha_one_targets = false;
    uint32_t gxm_display_queue = 3;        // display images queued ahead (3 or 4): M17-D13's trial
    // Inclusive windows of executed frames whose time scopes the gxm renderer sums and reports at exit (M17-D17's
    // "Reported", --gxm-scope-windows). Empty: none. The gxm renderer also reports its GPU-limit signals over them (spec
    // M18-D1, gxm/m17/gpu_limit.h).
    std::vector<std::pair<uint64_t, uint64_t>> gxm_scope_windows;
    // The Razor GPU live metrics group the gxm renderer collects and reports over gxm_scope_windows (--gxm-gpu-live,
    // gxm/m17/gpu_live.h): 0 parameter-buffer usage, 1-3 overview 1-3. -1: off.
    int gxm_gpu_live = -1;
    // Spec M18-D4.13 (--gxm-resident-mirror): the gxm renderer draws resident vertex runs from copies in a 24 MiB CDRAM
    // pool instead of the guest block, which the GPU reads slowly. Only with resident_memory.
    bool gxm_resident_mirror = true;
    // Spec M22-D1 (--gxm-validate): the gxm renderer runs validate() on every frame. Off by default: it cost 1.1 ms a frame of
    // the render thread, and the frames the recorder makes pass it.
    bool gxm_validate = false;
    // Spec M27-D2 (--gxm-native-vertex-math): an NV2A draw the bounded lowering qualifies for draws with the native-
    // arithmetic program (xshader::VertexArithmetic::Native: the USSE's products and dots, last bits not the NV2A's).
    // On by default (spec M27-D2, the user's ruling of 2026-11-06).
    bool gxm_native_vertex_math = true;
    // The gxm backend's GPU-limit signal (spec M18-D1): how long the run's FrameQueue has held a frame the render thread
    // has not popped (FrameQueue::queued_for_ns), read at the end of each GPU wait inside execute(). Empty: never.
    std::function<uint64_t()> frame_queued_for_ns;
    // The patched-program caches' budgets (M17-D10 "Patched objects": census-sized, never evicted; a full cache fails
    // execute()). Not command-line options: the game's routes patch at most 36 vertex and 25 fragment programs (the
    // census), so these defaults leave a margin; the device fixtures (apps/gxm_smoke), which patch every combiner and
    // blend they check, set their own.
    uint32_t gxm_patched_vertex_programs = 96;
    uint32_t gxm_patched_fragment_programs = 64;
    // Both the GLES2 and the gxm renderers (M17-D12 lever 5): cache the opaque-alpha vertex scan by vertex-buffer
    // identity. Off until the lever is measured and kept.
    bool cache_opaque_scan = false;
    // The gxm backend only (spec M17-D5a): the frame recordings' arenas, the uncached memblocks the Vita host lent the
    // FrameQueue (FrameReservation::blocks). The renderer maps each whole block (arena and guard) READ once when it
    // creates its device, and draws a vertex or index run that lies in one where it is instead of copying it into a
    // frame slot. Empty: every run is copied, as on a desktop.
    std::vector<ArenaBlock> frame_arenas;
    // The gxm backend only (spec M18-D4.11): the memory resident ranges name (the guest block, also registered with
    // set_resident_memory), mapped READ once when the renderer creates its device, so a resident vertex run is drawn
    // where it lies. `data` null: none; a resident run is then copied into a frame slot.
    ArenaBlock resident_memory;
};
using SdlGpuOptions = GpuOptions;   // the SDL GPU backend's name for them, from before the GLES2 backend

// The SDL3 GPU backend (spec M3a-D3, M3b §4.2, umbrella D6) presenting to `window`. It must be created, used and
// destroyed on the thread that created the window: SDL acquires a window's swapchain only on that thread. Frames render
// into an offscreen 640x480 back buffer that is scaled to the window (plan ruling R2). The device takes DXBC shaders
// only, which pins Direct3D 12 (spec M3b-D3). nullptr with `err` set when no Direct3D 12 device can be created (risk
// M3b-R5), the window cannot be claimed, or the fixed programs and back buffer cannot be created.
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, const SdlGpuOptions& options, std::string& err);

// The OpenGL ES 2.0 backend (spec M13 §3, M15; libs/rhi/src/gles2/). It draws what the SDL GPU backend draws, with the
// same fixed vertex program and register-combiner pixel program written in GLSL ES 1.00, so it runs on any GLES2-class
// GPU:
//   - on a desktop, through an OpenGL ES 2.0 context SDL3 makes on `window`, which must have been created with
//     XPLAT_WINDOW_OPENGL_ES (xplat_window_create_ex). Tests and the host's --renderer gles2 use it;
//   - on the PS Vita, through vitaGL on the 960x544 display (`window` is then only the event pump's).
// Frames render into an offscreen 640x480 back buffer that is scaled to the display with its 4:3 shape kept. It must
// be created, used and destroyed on the window's thread, which holds the GL context. nullptr with `err` set when no
// OpenGL ES 2.0 context can be made, or the programs do not compile.
std::unique_ptr<Backend> create_gles2_backend(xplat_window* window, const GpuOptions& options, std::string& err);

// Frame probe statistics (spec M3b §4.7, M3b-D10), a pure function: how many pixels of an RGBA8 image differ from the
// clear colour, and how many distinct colours it has. Only R, G and B are compared and counted: the window shows no
// alpha. The clear colour is rounded to bytes the way the GPU stores it.
//
// dhash is the image's 64-bit difference hash (spec M5-D6), which the golden-frame test compares within a Hamming
// distance. The image is split into a grid of 9 columns by 8 rows: cell column c covers x in [c * width / 9,
// (c + 1) * width / 9), row r covers y in [r * height / 8, (r + 1) * height / 8). Each cell's mean luminance is
// 0.299 R + 0.587 G + 0.114 B. Bit 8 * r + c is set when cell (c, r) is brighter than cell (c + 1, r).
struct ProbeResult {
    double differs_percent;
    uint32_t colours;
    uint64_t dhash;
};
ProbeResult probe_image(const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4]);
// "probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours, dhash <h>", p with one decimal, rrggbb the clear
// colour's bytes and h the 16-digit dHash, both in lowercase hex.
std::string format_probe_line(uint64_t frame, const ProbeResult& r, const float clear_rgba[4]);
// The frame's last colour clear, from a pass begin or a Clear command, in command order (spec M3b §4.7). Opaque black
// when the frame clears no colour.
void last_color_clear(const FrameList& frame, float rgba[4]);

// A bounded hand-off from one producer (the game's D3D thread) to one consumer (the render thread). Pushing never
// blocks the game by default: when the queue is full the oldest pending frame is dropped, because the newest frame is the one
// worth showing (spec M3a §4.3, Swap); the dropped frame's texture commands move into the frame after it (plan ruling
// R4). Frames listed with keep() are never dropped (spec M5-D8): the oldest frame not listed goes instead, so the
// queue may exceed its capacity by the number of listed frames pending. The separate M16 census uses preserve_all()
// and recycled-storage backpressure instead, and so does a probe comparison (keep_every_frame, spec M17-D16).
// Thread-safe after startup configuration.
// The storage each recording of a FrameQueue is given when it is first acquired (FrameList::reserve).
struct FrameReservation {
    // A constructor rather than an aggregate, so `{arena_bytes, draws}` leaves the blocks empty without GCC's
    // -Wmissing-field-initializers (-Wextra) warning for the member it does not name.
    FrameReservation() = default;
    FrameReservation(size_t arena, size_t draw_records, std::vector<ArenaBlock> lent = {})
        : arena_bytes(arena), draws(draw_records), blocks(std::move(lent)) {}
    size_t arena_bytes = 0;   // 0: no fixed reservation; recordings grow as they need
    size_t draws = 0;
    // Spec M17-D5a: the storage the host allocated for the arenas (the PS Vita's memblocks), one block per recording.
    // Each fresh recording is bound to the next block not yet lent (FrameList::bind_block), in order, instead of
    // reserving arena_bytes on the heap; a fresh recording beyond the blocks reserves arena_bytes as before. A block is
    // lent once and comes back with its recording: the queue keeps every returned recording, which needs a nonzero
    // fresh-recording budget (the constructor throws std::invalid_argument without one).
    std::vector<ArenaBlock> blocks;
};

class FrameQueue {
public:
    // A nonzero fresh_recordings budget limits recording owners (M15 memory
    // note). A discarded spare returns its allowance for a fresh acquisition;
    // otherwise acquisitions wait for recycled storage. The producer must
    // acquire each recording here; zero retains desktop nonblocking behavior.
    //
    // A non-zero `reservation` fixes the size of every recording: each fresh one reserves that arena and draw
    // storage when it is acquired, and the queue lets a dropped frame's passes move only into room the receiver
    // already has. The recordings then never allocate again as they circulate (docs/superpowers/notes/
    // 2026-10-17-arena-fragmentation.md). A frame that outgrows its reservation still records, and is counted in
    // rhi::arena_stats(), as is a frame that outgrew its block (FrameList::outgrew_block).
    explicit FrameQueue(size_t capacity = 2, size_t fresh_recordings = 0, FrameReservation reservation = {});
    ~FrameQueue();
    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    // The frame numbers never to drop: the probed frames (spec M5-D8). Set once, before the first push.
    void keep(std::vector<uint64_t> frame_numbers);
    // M16-D1 census: call before the first acquisition. Keep every recording,
    // warming at most capacity+1 owners, then waiting for recycled storage.
    void preserve_all();
    // Spec M17-D16 (amended 2026-10-18, D15.5), --keep-every-frame: the queue drops no frame, so nothing is absorbed
    // into a later frame and two runs of one deterministic input execute the same frames with the same commands (a
    // dropped frame's target passes move into the next frame, or are discarded for want of room, and colour a later
    // frame reads from a target then differs). push() never drops; acquire_frame() makes the producer wait for a
    // recording to come back instead. A queue with a fresh-recording budget keeps it (its recordings, and the Vita's
    // lent arena blocks, stay as many); one without gets preserve_all()'s capacity + 1. Call before the first
    // acquisition, like preserve_all().
    void keep_every_frame();
    // Returns how many frames were dropped to make room: 0, or 1 when the queue was full.
    size_t push(FrameList&& frame);
    // Takes the oldest frame, waiting up to timeout_ns for one (0 = do not wait). False on timeout.
    bool pop_wait(FrameList& out, uint64_t timeout_ns);
    // One cleared spare frame is shared between producer and consumer (M15 memory note). Acquisition moves it
    // out; recycling keeps the larger arena and discards resource snapshots before retaining storage.
    // Waits release the queue lock. Producer/consumer calls must finish before destruction.
    FrameList acquire_frame();
    void recycle_frame(FrameList&& frame);
    uint64_t dropped() const;
    // How often, and for how long in all, acquire_frame waited for a recording to come back: the game thread waiting
    // for the render thread (and, while recordings are parked, for the GPU, spec M17-D5a).
    struct StorageWaits {
        uint64_t count = 0;
        uint64_t ns = 0;
    };
    StorageWaits storage_waits() const;

    // The thread census's waits (spec M18-D1, the frame-prep review's fix L1175-1176). While acquire_frame waits for
    // recycled storage, its time is split by who held the oldest outstanding recording: a recording the consumer
    // popped and parked until the GPU's fence passes (M17-D5a; note_parked), one it popped and is executing, or one
    // still queued. The split is re-evaluated at every queue event, so a wait that starts while the render thread
    // executes and ends after it parked the recording is split between the two. Times are xplat_monotonic_ns.
    enum class Holder : uint8_t { GpuFence, Queued, Executing, Other, kCount };
    struct WaitStats {
        uint64_t acquire_waits = 0;                         // how often acquire_frame waited
        uint64_t acquire_ns[size_t(Holder::kCount)] = {};   // its waiting time by holder
        uint64_t pop_waits = 0;                             // pop_wait calls that waited for a frame
        uint64_t pop_wait_ns = 0;                           // and how long, in all: the render thread idle for the game
        uint64_t acquire_total_ns() const;
    };
    WaitStats wait_stats() const;
    // The consumer keeps the recording it popped last after execute() returned, because the GPU still reads its arena
    // (spec M17-D5a item 4). wait_stats counts the game's waits for it as GPU-fence waits until it is recycled.
    void note_parked();
    // Spec M18-D4.11: waits until every frame pushed so far has been recycled: none queued, executing or parked, so the
    // GPU has finished reading every one of them (a parked recording is recycled when its fence passes). The producer's
    // own recording, not pushed yet, does not count. For the rare Lock of a vertex buffer that a pushed frame still
    // names in place; it polls every 200 us rather than adding a condition to every recycle.
    void wait_until_drained();
    // Spec M18-D4.11: whether no recording pushed and not yet recycled holds a frame numbered `frame_number` or lower
    // (FrameList::oldest_frame, which a dropped frame's number reaches through the frame that absorbed it). The front
    // uses it to skip the wait above when the frames that named a buffer have all come back.
    bool recycled_through(uint64_t frame_number) const;
    // How long the queue has held at least one frame the consumer has not popped (xplat_monotonic_ns), or 0 when it
    // holds none: for the GPU-limit signal of spec M18-D1, the part of a GPU wait during which a frame was waiting.
    uint64_t queued_for_ns() const;

private:
    void recycle_locked(FrameList&& frame); // Caller holds lock_; frame has already been reset.
    // Whether recordings have fixed storage (a reservation or blocks): the queue then keeps every recording returned.
    bool reserved() const { return reservation_.arena_bytes != 0 || !reservation_.blocks.empty(); }
    // Under lock_, before and after a change that can move the holder: adds the time since the last change to the
    // current holder of a waiting producer, then re-evaluates it.
    void account_wait_locked();
    Holder holder_locked() const;
    size_t capacity_;
    FrameReservation reservation_;
    size_t blocks_lent_ = 0;   // reservation_.blocks[0, blocks_lent_) are bound to recordings
    size_t fresh_recordings_left_;
    bool wait_for_recycled_;
    bool preserve_all_ = false;   // push() never drops (preserve_all, keep_every_frame)
    bool reusable_ready_ = false; // A clear-only frame is ready even with no vertex bytes.
    FrameList reusable_;
    std::vector<FrameList> spares_;   // reserved recordings that came back, ready to be acquired (see recycle_locked)
    std::vector<uint64_t> kept_;   // sorted
    std::deque<FrameList> frames_;
    // The oldest frame number of every recording pushed and not yet recycled (recycled_through), under lock_.
    std::multiset<uint64_t> outstanding_;
    uint64_t dropped_ = 0;
    StorageWaits storage_waits_;
    // The census's wait accounting (wait_stats), under lock_.
    WaitStats wait_stats_;
    size_t consumer_executing_ = 0;   // popped and neither parked nor recycled
    size_t consumer_parked_ = 0;      // parked (note_parked) and not recycled
    bool producer_waiting_ = false;   // acquire_frame is waiting for storage
    Holder holder_ = Holder::Other;   // the waiting producer's holder since holder_since_ns_
    uint64_t holder_since_ns_ = 0;
    uint64_t nonempty_since_ns_ = 0;  // when frames_ last went from empty to not empty; 0 while empty
    xplat_mutex* lock_;
    xplat_cond* arrived_;
    xplat_cond* recycled_;
};

}  // namespace rhi
