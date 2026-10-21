#pragma once
// Draws on the device (spec M17-D4, D5, D6, D9a, D20; plan Task 30). Vita only.
//
// DrawEmitter turns one recorded draw into libgxm calls. Every decision is a portable planner's (frame_walk, state_shadow,
// geometry_plan, slot_ring, uniform_plan, sampler_words, program_keys, miss_policy): this class applies them in order and
// owns the memory they hand out.
//
// A draw, in this order (the data a draw reads is always written before the sceGxmDraw that reads it, libgxm requires it):
//   0. an indexed draw's indices are checked against the 16-bit limit (geometry_plan.h), before anything is written;
//   1. the vertex run is placed. When it lies in one of the Device's mapped frame arenas (the recording's arena is a
//      block the host lent it, spec M17-D5a) the GPU reads it where it is, and an NV2A draw whose lowering is still
//      undecided (an FVL draw, VertexDrawData::create_deferred) is proved by scanning the run there
//      (VertexBoundsScan::bounded). Otherwise the run is copied into the current frame slot (M17-D5), and the copy
//      proves an undecided draw's bytes as it moves them (VertexBoundsScan::copy_bounded: the run is read once, K1,
//      spikes note "Render-thread cost per draw"). Either way the bounded-or-strict decision is made from that verdict;
//   2. the keys: KeyDeriver::derive_ids, which therefore sees the decided lowering (program_keys.h);
//   3. the opaque-alpha certificate is counted (M17-D20);
//   4. the programs: miss policy, bank lookup, patched programs, by key ids (program_cache_vita.h);
//   5. the index run is placed as the vertex run is (in place, or copied into the slot), or the generated indices are
//      written into the slot;
//   6. the uniform blocks are planned and written (M17-D6): NV2A constants, the fixed-function block, the fragment block;
//   7. the textures are prepared: arena revisions noted against the scene about to be submitted, control words made once per
//      (revision, sampler) and remembered (M17-D7);
//   8. the state shadow is diffed against what the draw wants and only the changed calls are made (M17-D4);
//   9. the default uniform buffers are reserved and written, when the planner says so (M17-D6);
//  10. sceGxmDraw, once per piece of a split draw.
// A draw with too few vertices for its primitive draws nothing: it is keyed, counted and resolved (a strict-bank miss
// still fails it) and copies nothing.
//
// Single-threaded: the render thread owns it (M17-D2). It allocates no GPU memory: it sub-allocates the Device's pools.
#include <psp2/gxm.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <rhi/address_map.h>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/geometry_plan.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/resident_mirror.h"
#include "gxm/m17/slot_ring.h"
#include "gxm/m17/fixed_cull.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/texture_arena.h"
#include "gxm/m17/uniform_plan.h"
#include "gxm/m17/vita/device.h"
#include "gxm/m17/vita/program_cache_vita.h"
#include "opaque_alpha.h"

namespace rhi::gxm::m17::vita {

// A colour render target the draws sample (spec M17-D7): a LINEAR RGBA8 surface in the target pool, sampled in place. The
// owner of the targets (plan Tasks 26 and 29) answers; the texture arena knows only Sampled textures.
struct ColorTargetView {
    const void* pixels = nullptr;   // the surface's memory
    uint32_t width = 0, height = 0;
    uint64_t generation = 0;        // unique per surface memory: a control word made for one is never reused for another
};
class ColorTargetSource {
public:
    virtual ~ColorTargetSource() = default;
    // True and `view` filled when `id` is a colour target.
    virtual bool color_target(TextureId id, ColorTargetView& view) const = 0;
};

// The objects behind the identities of a BoundState, for the calls of one Delta.
struct Bindings {
    const SceGxmVertexProgram* vertex_program = nullptr;
    const SceGxmFragmentProgram* fragment_program = nullptr;
    const void* streams[kStreamCount] = {};
    const void* vertex_buffer[kUniformBufferSlots] = {};
    const void* fragment_buffer[kUniformBufferSlots] = {};
    const SceGxmTexture* textures[kTextureUnits] = {};
};

// Makes the libgxm calls `delta` stands for, in the order state_shadow.h fixes: programs, stream bases, textures, user
// buffer bases, depth, stencil, cull, polygon mode, fragment enable, viewport, region clip. The default uniform buffers
// are not part of it (they follow UniformPlanner::default_needs_reserve). Also used by the clear and present code, which
// rebind behind the draws' shadow.
bool emit_delta(SceGxmContext* context, const Delta& delta, const Bindings& bindings, std::string& err);

// A block reserved in the frame slots.
struct SlotBlock {
    uint8_t* data = nullptr;
    size_t slot = 0;
    size_t offset = 0;
};

// Whether the opaque-alpha certificate (M17-D20) held for `call`, from what key derivation decided (`fragment` is the
// draw's fragment key): the stage family with the compare Greater whose compiled compare became Always. It is exactly the
// GLES2 backend's `opaque` for the draw (an NV2A draw, a combiner draw and a point-size draw are never certified).
bool opaque_certificate_held(const DrawCall& call, const FragmentProgramKey& fragment);

struct DrawEmitterConfig {
    bool compat = false;   // --gxm-gles2-compat (M17-D1's table): the key derivation's flag
};

class DrawEmitter {
public:
    using Log = std::function<void(const std::string&)>;

    DrawEmitter(Device& device, ProgramCache& programs, TextureArena& textures, BackendStats& stats,
                const DrawEmitterConfig& config = {}, Log log = {});
    DrawEmitter(const DrawEmitter&) = delete;
    DrawEmitter& operator=(const DrawEmitter&) = delete;

    // Colour targets the draws may sample. Optional: a draw that samples an unknown texture fails.
    void set_color_targets(const ColorTargetSource* targets) { targets_ = targets; }

    // Once, before the first frame: CHECKS the static memory create_device wrote (write_static_memory in device_vita.h): the
    // arena's constant block (static_data.h), the sequential indices and the frame slots' zero guards. It writes none of
    // it. Then makes the slot ring over Device::frame_slots.
    bool initialize(std::string& err);

    // A frame of draws. `last_scene_serial` is the serial of the frame's LAST scene (the backend plans every scene before
    // executing any, slot_ring.h). Slots whose scenes have finished are freed first.
    bool begin_frame(uint32_t last_scene_serial, std::string& err);
    // After the frame's last draw (also after a failed one): tags the slots with the frame's serial and reports
    // statistics.
    void end_frame();

    // Call right after sceGxmBeginScene: viewport, region clip and the default uniform reservations are gone, and the
    // per-scene state is set (two-sided off, libgxm's 1e-5 W clamp on in every mode, spec M17-D4: the culls run on
    // positions divided by w, so a vertex behind the camera must not be divided by a negative w).
    void scene_began();
    // The clear and present code set programs behind the shadow's back: tell the default-uniform planner (a program change
    // drops a reservation) and invalidate whatever else they touched with shadow().invalidate().
    void note_external_programs(uint32_t vertex_id, uint32_t fragment_id);

    // Space in the frame slots for geometry the clear and present code write themselves. Waits like a draw's own
    // reservations do (spec M17-D2).
    bool reserve(size_t bytes, size_t align, SlotBlock& out, std::string& err);

    // One draw. The emitter derives its keys with `deriver` once the vertex run is in the slot (see the file comment);
    // the deriver has seen every texture command the draw's keys depend on (KeyDeriver::apply_uploads), and its table()
    // is the one the ProgramCache was made with. `depth_attachment` is whether the scene has a depth surface (raster
    // fields). False with `err` set on any failure; the render loop ends with it.
    bool draw(const FrameList& frame, const DrawCall& call, KeyDeriver& deriver, bool depth_attachment, std::string& err);

    // The vertex and index runs of the current (or last) frame drawn where its arena holds them (spec M17-D5a): the GPU
    // reads them after execute() returns, until the frame's last scene's vertex notification.
    uint64_t runs_in_place() const { return runs_in_place_; }
    // Spec M18-D4.13: after the frame's scenes are submitted, the newest serial, which the frame's resident-mirror
    // copies are read until (resident_mirror.h). Call once per execute.
    void frame_submitted(uint32_t serial) { mirror_.frame_submitted(serial); }
    const ResidentMirror::Stats& mirror_stats() const { return mirror_.stats(); }
    bool mirror_attached() const { return mirror_.attached(); }

    StateShadow& shadow() { return shadow_; }
    UniformPlanner& uniforms() { return uniforms_; }
    const SlotRing& slots() const { return *slots_; }
    const detail::OpaqueCounter& opaque_counter() const { return opaque_; }

private:
    struct PreparedTexture {
        SceGxmTexture texture;
        uint64_t id = 0;   // the identity the shadow compares
    };
    enum BlockKind { kNv2aBlock, kFixedBlock, kFragmentBlock, kBlockKinds };

    bool inputs_for(const DrawCall& call, KeyId vertex_key, const KeyTable& keys, KeyId& out, std::string& err);
    // [data, data + bytes) when it lies inside one of the Device's mapped frame arenas (spec M17-D5a), else nullptr.
    const uint8_t* in_frame_arena(const uint8_t* data, size_t bytes) const;
    // [data, data + bytes) when it lies inside the mapped guest block, short of its overfetch margin (spec M18-D4.11),
    // else nullptr.
    const uint8_t* in_resident(const uint8_t* data, size_t bytes) const;
    // The bounds scan of a resident run, kept until resident_epoch() moves (spec M18-D4.11): resident bytes do not
    // change while any recording names them, so a buffer drawn every frame is scanned once.
    bool resident_bounded(const DrawCall& call, const uint8_t* run, size_t count);
    // Spec M18-D4.19: whether a fixed-function triangle draw of a resident run lies wholly beyond a side of the screen
    // (fixed_cull.h), from its run's box, kept until resident_epoch() moves as the scans are.
    bool culled(const FrameList& frame, const DrawCall& call);
    bool copy_run(const FrameList& frame, ArenaRange run, size_t bytes, SlotBlock& out, std::string& err);
    bool place_vertices(const FrameList& frame, const DrawCall& call, size_t bytes, SlotBlock& out, std::string& err);
    bool copy_vertices(const FrameList& frame, const DrawCall& call, size_t bytes, SlotBlock& out, std::string& err);
    bool write_block(const Block& block, BlockKind kind, const void*& address, std::string& err);
    const PreparedTexture* prepare_texture(const DrawCall& call, int stage, std::string& err);
    bool wait_for_submitted(std::string& err);
    bool reserve_defaults(const PatchedVertex& vertex, const DrawCall& call, uint32_t joint_id, std::string& err);
    void note_slot(size_t slot);

    Device& device_;
    ProgramCache& programs_;
    TextureArena& textures_;
    BackendStats& stats_;
    DrawEmitterConfig config_;
    Log log_;
    const ColorTargetSource* targets_ = nullptr;

    std::unique_ptr<SlotRing> slots_;
    StateShadow shadow_;
    UniformPlanner uniforms_;
    detail::OpaqueCounter opaque_;

    bool frame_open_ = false;
    uint64_t runs_in_place_ = 0;   // this frame's (begin_frame resets it)
    // Spec M18-D4.13: copies of resident runs in the device's resident-mirror pool; unattached without one.
    ResidentMirror mirror_;
    // resident_bounded's verdicts, by run address, vertex count and layout; cleared when the epoch moves.
    AddressMap<uint64_t, bool> resident_scans_;   // no division per lookup on the Cortex-A9 (rhi/address_map.h)
    uint64_t resident_scans_epoch_ = 0;
    // culled()'s boxes, by run address and length; the entry keeps both, so a key two runs share is told apart.
    struct CullBox {
        const uint8_t* run = nullptr;
        uint32_t bytes = 0;
        bool known = false;   // the run has a finite position box
        PositionBox box;
    };
    AddressMap<uint64_t, CullBox> cull_boxes_;
    uint64_t cull_boxes_epoch_ = 0;
    size_t current_slot_ = SIZE_MAX;
    bool slot_changed_ = false;
    const void* last_block_[kBlockKinds] = {};
    bool scene_fresh_ = false;
    bool scene_state_set_ = false;

    // The inputs ids of recent (program, layout) pairs: an NV2A program is its snapshot, a fixed-function program its key
    // id. A draw mostly repeats one of the last few; an entry not found is worked out (nv2a_vertex_inputs,
    // fixed_vertex_inputs) and interned, replacing the least recently used. An NV2A entry watches its snapshot with a
    // weak_ptr and matches only while the snapshot lives: a live object's address cannot belong to another, and the memo
    // keeps no deleted program alive (holding it would also stop KeyDeriver::release_unused_programs, which lets go of
    // a program only the key memo still holds).
    struct InputsMemo {
        bool valid = false;
        VertexMode mode = VertexMode::FixedFunction;
        VertexLayout layout;
        const VertexProgramSnapshot* address = nullptr;
        std::weak_ptr<const VertexProgramSnapshot> snapshot;
        KeyId fixed_key = 0;
        KeyId inputs = 0;
        uint64_t last_use = 0;
    };
    static constexpr size_t kInputsMemoEntries = 16;
    std::array<InputsMemo, kInputsMemoEntries> inputs_memo_;
    size_t last_inputs_ = 0;
    uint64_t inputs_clock_ = 0;

    AddressMap<uint64_t, PreparedTexture> prepared_;   // no division per lookup on the Cortex-A9 (rhi/address_map.h)
    uint64_t next_texture_id_ = 1;
    uint64_t peak_frame_bytes_ = 0;
};

}  // namespace rhi::gxm::m17::vita
