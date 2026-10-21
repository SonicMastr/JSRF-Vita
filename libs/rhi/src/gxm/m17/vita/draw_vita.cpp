#include "gxm/m17/vita/draw_vita.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>

#include <rhi/vertex_bounds.h>
#include <rhi/vertex_payload.h>

#include "gxm/m17/sampler_words.h"
#include "gxm/m17/vita/gpu_waits_vita.h"
#include "gxm/m17/vita/texture_arena_vita.h"

namespace rhi::gxm::m17::vita {

// plan_types.h carries libgxm's values so the portable planners never include <psp2/gxm.h>; this translation unit is where
// that is proved against the real header (and, through the shim, against the SDK's values).
static_assert(uint32_t(GxmPrimitive::Triangles) == SCE_GXM_PRIMITIVE_TRIANGLES, "primitive");
static_assert(uint32_t(GxmPrimitive::Lines) == SCE_GXM_PRIMITIVE_LINES, "primitive");
static_assert(uint32_t(GxmPrimitive::Points) == SCE_GXM_PRIMITIVE_POINTS, "primitive");
static_assert(uint32_t(GxmPrimitive::TriangleStrip) == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, "primitive");
static_assert(uint32_t(PolygonMode::TriangleFill) == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL, "polygon mode");
static_assert(uint32_t(PolygonMode::Line) == SCE_GXM_POLYGON_MODE_LINE, "polygon mode");
static_assert(uint32_t(PolygonMode::Point) == SCE_GXM_POLYGON_MODE_POINT, "polygon mode");
static_assert(uint32_t(CullMode::None) == SCE_GXM_CULL_NONE, "cull");
static_assert(uint32_t(CullMode::Clockwise) == SCE_GXM_CULL_CW, "cull");
static_assert(uint32_t(CullMode::CounterClockwise) == SCE_GXM_CULL_CCW, "cull");
static_assert(uint32_t(DepthFunc::Never) == SCE_GXM_DEPTH_FUNC_NEVER, "depth func");
static_assert(uint32_t(DepthFunc::Less) == SCE_GXM_DEPTH_FUNC_LESS, "depth func");
static_assert(uint32_t(DepthFunc::Equal) == SCE_GXM_DEPTH_FUNC_EQUAL, "depth func");
static_assert(uint32_t(DepthFunc::LessEqual) == SCE_GXM_DEPTH_FUNC_LESS_EQUAL, "depth func");
static_assert(uint32_t(DepthFunc::Greater) == SCE_GXM_DEPTH_FUNC_GREATER, "depth func");
static_assert(uint32_t(DepthFunc::NotEqual) == SCE_GXM_DEPTH_FUNC_NOT_EQUAL, "depth func");
static_assert(uint32_t(DepthFunc::GreaterEqual) == SCE_GXM_DEPTH_FUNC_GREATER_EQUAL, "depth func");
static_assert(uint32_t(DepthFunc::Always) == SCE_GXM_DEPTH_FUNC_ALWAYS, "depth func");
// The stencil compare uses the depth compare's names (state_shadow.h), and the SDK's stencil function values are the depth
// function values shifted left by three (SceGxmStencilFunc: LESS 0x02000000 against SceGxmDepthFunc: LESS 0x00400000).
static_assert(uint32_t(DepthFunc::Never) << 3 == SCE_GXM_STENCIL_FUNC_NEVER, "stencil func");
static_assert(uint32_t(DepthFunc::Less) << 3 == SCE_GXM_STENCIL_FUNC_LESS, "stencil func");
static_assert(uint32_t(DepthFunc::Equal) << 3 == SCE_GXM_STENCIL_FUNC_EQUAL, "stencil func");
static_assert(uint32_t(DepthFunc::LessEqual) << 3 == SCE_GXM_STENCIL_FUNC_LESS_EQUAL, "stencil func");
static_assert(uint32_t(DepthFunc::Greater) << 3 == SCE_GXM_STENCIL_FUNC_GREATER, "stencil func");
static_assert(uint32_t(DepthFunc::NotEqual) << 3 == SCE_GXM_STENCIL_FUNC_NOT_EQUAL, "stencil func");
static_assert(uint32_t(DepthFunc::GreaterEqual) << 3 == SCE_GXM_STENCIL_FUNC_GREATER_EQUAL, "stencil func");
static_assert(uint32_t(DepthFunc::Always) << 3 == SCE_GXM_STENCIL_FUNC_ALWAYS, "stencil func");
static_assert(uint32_t(StencilOp::Keep) == SCE_GXM_STENCIL_OP_KEEP, "stencil op");
static_assert(uint32_t(StencilOp::Zero) == SCE_GXM_STENCIL_OP_ZERO, "stencil op");
static_assert(uint32_t(StencilOp::Replace) == SCE_GXM_STENCIL_OP_REPLACE, "stencil op");
static_assert(uint32_t(StencilOp::Increment) == SCE_GXM_STENCIL_OP_INCR, "stencil op");
static_assert(uint32_t(StencilOp::Decrement) == SCE_GXM_STENCIL_OP_DECR, "stencil op");
static_assert(uint32_t(StencilOp::Invert) == SCE_GXM_STENCIL_OP_INVERT, "stencil op");
static_assert(uint32_t(StencilOp::IncrementWrap) == SCE_GXM_STENCIL_OP_INCR_WRAP, "stencil op");
static_assert(uint32_t(StencilOp::DecrementWrap) == SCE_GXM_STENCIL_OP_DECR_WRAP, "stencil op");
static_assert(uint32_t(AddressMode::Repeat) == SCE_GXM_TEXTURE_ADDR_REPEAT, "address mode");
static_assert(uint32_t(AddressMode::Mirror) == SCE_GXM_TEXTURE_ADDR_MIRROR, "address mode");
static_assert(uint32_t(AddressMode::Clamp) == SCE_GXM_TEXTURE_ADDR_CLAMP, "address mode");

namespace {

// The slot memory a block of bytes is copied at: the GPU reads vertex streams and uniform buffers from here (M17-D5).
constexpr size_t kRunAlignment = 64;
// Spec M18-D4.13: the most bytes the resident mirror copies in one frame (resident_mirror.h).
constexpr size_t kMirrorFrameBudget = size_t(4) << 20;
// The most prepared control words remembered; cleared between frames when exceeded (ids keep growing, so the shadow just
// rebinds).
constexpr size_t kMaxPreparedTextures = 4096;

std::string code_text(int code) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(code));
    return text;
}

bool failed(const char* what, int code, std::string& err) {
    if (code >= 0) return false;
    err = std::string("GXM ") + what + " failed: " + code_text(code);
    return true;
}

uint64_t address_of(const void* pointer) { return uint64_t(reinterpret_cast<uintptr_t>(pointer)); }

// Control words packed into 24 bits: the key of the prepared-texture memo, together with the texture's identity.
uint64_t pack_words(const SamplerWords& words) {
    uint64_t packed = 0;
    packed |= uint64_t(words.min);                       // 1 bit
    packed |= uint64_t(words.mag) << 1;                  // 1
    packed |= uint64_t(words.u) << 2;                    // 2
    packed |= uint64_t(words.v) << 4;                    // 2
    packed |= uint64_t(words.mip_count & 15u) << 6;      // 4 (a chain has at most 13 levels, M17-D7)
    packed |= uint64_t(words.mip_linear) << 10;          // 1
    packed |= uint64_t(words.bias_form) << 11;           // 2
    packed |= uint64_t(words.lod_bias_word & 63u) << 13; // 6
    packed |= uint64_t(words.fold_u) << 19;              // 1 (the fold is a shader bit, but it identifies the binding)
    packed |= uint64_t(words.fold_v) << 20;              // 1
    return packed;
}

SceGxmTextureAddrMode to_address(WordAddress mode) {
    switch (mode) {
        case WordAddress::Repeat: return SCE_GXM_TEXTURE_ADDR_REPEAT;
        case WordAddress::Mirror: return SCE_GXM_TEXTURE_ADDR_MIRROR;
        case WordAddress::Clamp: return SCE_GXM_TEXTURE_ADDR_CLAMP;
    }
    return SCE_GXM_TEXTURE_ADDR_REPEAT;
}

SceGxmTextureFilter to_filter(WordFilter filter) {
    return filter == WordFilter::Linear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
}

// The words onto a control word made by sceGxmTextureInit* (spec M17-D7, D8). A LINEAR target has no mip chain, no
// MIRROR (the shader folds it, sampler_words.h) and keeps its one level.
bool apply_words(SceGxmTexture& texture, const SamplerWords& words, bool linear, uint32_t initialised_levels,
                 std::string& err) {
    if (failed("set texture min filter", sceGxmTextureSetMinFilter(&texture, to_filter(words.min)), err)) return false;
    if (failed("set texture mag filter", sceGxmTextureSetMagFilter(&texture, to_filter(words.mag)), err)) return false;
    if (failed("set texture u address", sceGxmTextureSetUAddrMode(&texture, to_address(words.u)), err)) return false;
    if (failed("set texture v address", sceGxmTextureSetVAddrMode(&texture, to_address(words.v)), err)) return false;
    if (!linear) {
        // MIP_FILTER_DISABLED still selects levels (M17-D7); mipmaps == false is a mip count of 1.
        if (failed("set texture mip filter",
                   sceGxmTextureSetMipFilter(&texture, words.mip_linear ? SCE_GXM_TEXTURE_MIP_FILTER_ENABLED
                                                                        : SCE_GXM_TEXTURE_MIP_FILTER_DISABLED), err))
            return false;
        if (words.mip_count != initialised_levels &&
            failed("set texture mip count", sceGxmTextureSetMipmapCount(&texture, words.mip_count), err))
            return false;
    }
    if (words.bias_form == BiasForm::ControlWord &&
        failed("set texture lod bias", sceGxmTextureSetLodBias(&texture, words.lod_bias_word), err))
        return false;
    return true;
}

}  // namespace

bool emit_delta(SceGxmContext* context, const Delta& delta, const Bindings& bindings, std::string& err) {
    const Field changed = delta.changed;
    const BoundState& to = delta.to;

    // Programs first: setting one drops the default uniform reservation (state_shadow.h), and the stream and buffer calls
    // below belong to the program just set.
    if (any(changed & Field::VertexProgram)) sceGxmSetVertexProgram(context, bindings.vertex_program);
    if (any(changed & Field::FragmentProgram)) sceGxmSetFragmentProgram(context, bindings.fragment_program);
    for (unsigned i = 0; i < kStreamCount; ++i)
        if (any(changed & stream_field(i)) && failed("set vertex stream", sceGxmSetVertexStream(context, i, bindings.streams[i]), err))
            return false;
    for (unsigned unit = 0; unit < kTextureUnits; ++unit)
        if (any(changed & texture_field(unit)) &&
            failed("set fragment texture", sceGxmSetFragmentTexture(context, unit, bindings.textures[unit]), err))
            return false;
    for (unsigned slot = 0; slot < kUniformBufferSlots; ++slot) {
        if (any(changed & vertex_buffer_field(slot)) &&
            failed("set vertex uniform buffer", sceGxmSetVertexUniformBuffer(context, slot, bindings.vertex_buffer[slot]), err))
            return false;
        if (any(changed & fragment_buffer_field(slot)) &&
            failed("set fragment uniform buffer", sceGxmSetFragmentUniformBuffer(context, slot, bindings.fragment_buffer[slot]),
                   err))
            return false;
    }

    if (any(changed & Field::Depth)) {
        sceGxmSetFrontDepthFunc(context, static_cast<SceGxmDepthFunc>(to.depth.func));
        sceGxmSetFrontDepthWriteEnable(context, to.depth.write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    }
    if (any(changed & Field::Stencil)) {
        const StencilBound& s = to.stencil;
        sceGxmSetFrontStencilFunc(context, static_cast<SceGxmStencilFunc>(uint32_t(s.func) << 3),
                                  static_cast<SceGxmStencilOp>(s.fail), static_cast<SceGxmStencilOp>(s.depth_fail),
                                  static_cast<SceGxmStencilOp>(s.pass), s.read_mask, s.write_mask);
        sceGxmSetFrontStencilRef(context, s.ref);
    }
    if (any(changed & Field::Cull)) sceGxmSetCullMode(context, static_cast<SceGxmCullMode>(to.cull));
    if (any(changed & Field::PolygonMode)) {
        // Without LINE mode a line draws black, and without POINT mode a point nothing (notes 2026-10-11-m16-gxm-lines.md,
        // -points.md); the mode survives scenes, so the shadow decides when to say it again.
        sceGxmSetFrontPolygonMode(context, static_cast<SceGxmPolygonMode>(to.polygon));
        if (to.polygon == PolygonMode::Line) sceGxmSetFrontPointLineWidth(context, 1);
    }
    if (any(changed & Field::FragmentEnable))
        sceGxmSetFrontFragmentProgramEnable(context, to.fragment_enabled ? SCE_GXM_FRAGMENT_PROGRAM_ENABLED
                                                                         : SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    if (any(changed & Field::Viewport)) {
        // Screen = offset + scale * clip / w, with the y scale negative so that D3D pixel row r is surface row r, and the
        // vertex programs' clip z (2 z - w) mapping back to D3D's depth (M17-D4, SDK sceGxmSetViewport).
        const Viewport& v = to.viewport;
        sceGxmSetViewport(context, v.x + v.width * 0.5f, v.width * 0.5f, v.y + v.height * 0.5f, -v.height * 0.5f,
                          (v.max_z + v.min_z) * 0.5f, (v.max_z - v.min_z) * 0.5f);
    }
    if (any(changed & Field::RegionClip)) {
        const RegionClip& r = to.region_clip;
        if (r.enabled) sceGxmSetRegionClip(context, SCE_GXM_REGION_CLIP_OUTSIDE, r.x_min, r.y_min, r.x_max, r.y_max);
        else sceGxmSetRegionClip(context, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    }
    return true;
}

bool opaque_certificate_held(const DrawCall& call, const FragmentProgramKey& fragment) {
    // KeyDeriver::derive sets certified_alpha to Always exactly when the certificate passed, and otherwise leaves the
    // draw's compare. The certificate's material needs FixedFunction, no combiners and the compare Greater, so Greater
    // with a compiled compare of Always can only mean it held.
    return call.program.vertex == VertexMode::FixedFunction && fragment.family == Family::Stage &&
           call.program.alpha_test == CompareFunc::Greater && fragment.certified_alpha == CompareFunc::Always;
}

DrawEmitter::DrawEmitter(Device& device, ProgramCache& programs, TextureArena& textures, BackendStats& stats,
                         const DrawEmitterConfig& config, Log log)
    : device_(device), programs_(programs), textures_(textures), stats_(stats), config_(config), log_(std::move(log)) {}

bool DrawEmitter::initialize(std::string& err) {
    if (!device_.constant_block) {
        err = "GXM draws: Device::constant_block is not allocated";
        return false;
    }
    // create_device (write_static_memory) is the only writer of the static memory; this only checks that it was written and
    // is still intact, so a second, different writer cannot creep back in.
    std::string why;
    if (!arena_prefix_intact(static_cast<const uint8_t*>(device_.constant_block), why)) {
        err = why;
        return false;
    }

    // The static sequential index buffer (M17-D5): every non-indexed draw reads 0, 1, 2, ... from it.
    if (!device_.sequential_indices.base || device_.sequential_indices.bytes < kMaxIndexedVertices * sizeof(uint16_t)) {
        err = "GXM draws: Device::sequential_indices is not allocated or too small";
        return false;
    }
    const uint16_t* sequential = static_cast<const uint16_t*>(device_.sequential_indices.base);
    for (uint32_t i = 0; i < kMaxIndexedVertices; ++i) {
        if (sequential[i] != i) {
            err = "GXM draws: the sequential index buffer is not 0, 1, 2, ... at entry " + std::to_string(i);
            return false;
        }
    }

    // Spec M18-D4.13: the resident mirror over the device's CDRAM pool, at most 4 MiB of copies a frame (heavy names
    // about 5 MiB of runs a frame, so a reset spreads its recopy over two frames rather than one).
    if (device_.resident_mirror.base)
        mirror_.attach(static_cast<uint8_t*>(device_.resident_mirror.base), device_.resident_mirror.bytes,
                       rhi::copy_run, kMirrorFrameBudget);

    std::array<Region, SlotRing::kSlots> regions;
    for (size_t i = 0; i < SlotRing::kSlots; ++i) {
        if (!device_.frame_slots[i].base) {
            err = "GXM draws: a frame slot is not allocated";
            return false;
        }
        regions[i].size = device_.frame_slots[i].bytes;
    }
    slots_ = std::make_unique<SlotRing>(regions);
    // Every slot ends in a zero guard (M17-D5), written once by create_device.
    for (size_t i = 0; i < SlotRing::kSlots; ++i) {
        const uint8_t* guard = static_cast<const uint8_t*>(device_.frame_slots[i].base) + slots_->guard_offset(i);
        for (size_t byte = 0; byte < regions[i].size - slots_->guard_offset(i); ++byte) {
            if (guard[byte] != 0) {
                err = "GXM draws: the guard that ends frame slot " + std::to_string(i) + " is not zero";
                slots_.reset();
                return false;
            }
        }
    }
    return true;
}

bool DrawEmitter::wait_for_submitted(std::string& err) {
    // sceGxmNotificationWait completes only when *address == value, so a wait names the newest submitted scene: the word
    // cannot pass it while this thread, the only one that submits scenes, is waiting (spec M17-D2).
    const uint32_t submitted = device_.serials.submitted;
    if (submitted == 0 || !serial_pending(*device_.serials.word, submitted)) return true;
    SceGxmNotification notification;
    notification.address = device_.serials.word;
    notification.value = submitted;
    // Timed for the GPU-limit signal (spec M18-D1, gpu_waits_vita.h).
    return !failed("wait for the frame slots", timed_notification_wait(&notification), err);
}

void DrawEmitter::note_slot(size_t slot) {
    if (current_slot_ != SIZE_MAX && slot != current_slot_) slot_changed_ = true;
    current_slot_ = slot;
}

bool DrawEmitter::reserve(size_t bytes, size_t align, SlotBlock& out, std::string& err) {
    if (!frame_open_) {
        err = "GXM draws: a frame slot was asked for outside a frame";
        return false;
    }
    std::optional<m17::Span> span = slots_->reserve(bytes, align);
    if (!span && slots_->waiting_can_help()) {
        // The next slot still holds a frame the GPU may be reading: wait once for the newest submitted scene, free what
        // the word has reached, and try again (spec M17-D2).
        if (!wait_for_submitted(err)) return false;
        slots_->retired(*device_.serials.word);
        span = slots_->reserve(bytes, align);
    }
    if (!span) {
        const SlotStats stats = slots_->stats();
        char message[200];
        if (slots_->waiting_can_help()) {
            std::snprintf(message, sizeof message,
                          "GXM frame slots: %zu bytes do not fit, and the next slot is still pending after waiting for "
                          "serial %u", bytes, device_.serials.submitted);
        } else {
            std::snprintf(message, sizeof message,
                          "GXM frame slots: a frame needs %zu bytes, more than two slots hold (%zu usable each)",
                          stats.failed_bytes, slots_->usable_bytes(0));
        }
        err = message;
        return false;
    }
    note_slot(span->slot);
    out.slot = span->slot;
    out.offset = span->offset;
    out.data = static_cast<uint8_t*>(device_.frame_slots[span->slot].base) + span->offset;
    return true;
}

bool DrawEmitter::begin_frame(uint32_t last_scene_serial, std::string& err) {
    if (!slots_) {
        err = "GXM draws: begin_frame before initialize";
        return false;
    }
    slots_->retired(*device_.serials.word);
    slots_->begin_frame(last_scene_serial);
    frame_open_ = true;
    runs_in_place_ = 0;
    current_slot_ = SIZE_MAX;
    slot_changed_ = false;
    // Blocks are never reused across frames, so slot retirement stays per frame (M17-D6).
    uniforms_.restart_reuse();
    std::fill(std::begin(last_block_), std::end(last_block_), nullptr);
    if (prepared_.size() > kMaxPreparedTextures) prepared_.clear();
    return true;
}

void DrawEmitter::end_frame() {
    if (!frame_open_) return;
    slots_->end_frame();
    frame_open_ = false;
    const SlotStats slot_stats = slots_->stats();
    stats_.slot_overflows = slot_stats.overflows;
    stats_.slot_peak_bytes = std::max<uint64_t>(stats_.slot_peak_bytes, slot_stats.peak_frame_bytes);
    stats_.uniforms_reused = uniforms_.stats().reused();
    stats_.uniforms_total = uniforms_.stats().blocks();
}

void DrawEmitter::scene_began() {
    shadow_.scene_began();
    // sceGxmBeginScene resets the region clip to the valid region, which is the default (SDK graphics guide 3.5): record
    // it as known so that a draw does not say it again.
    Delta region;
    region.changed = Field::RegionClip;
    region.to.region_clip = RegionClip{};
    shadow_.apply(region);
    scene_fresh_ = true;
    // The per-scene state: one front state serves both windings (two-sided off), and libgxm's W clamp stays on at its
    // default value 1e-5 (context.h), in every mode, as vitaGL leaves it (M17-D4, amended 2026-10-18). The clamp is not
    // a second NV2A clamp: the GPU divides by w before its back-face and off-screen culls and before clipping (GPU User's
    // Guide, MTE; context.h, sceGxmSetViewport), and w < 0 reaches it from every vertex family (the fixed-function and
    // pre-transformed programs pass the D3D clip w on, the NV2A tail keeps w's sign). With the clamp off, a vertex behind
    // the camera lands mirrored through the screen centre, so near-camera triangles of the ground and walls were
    // culled whole or drawn in the wrong place (notes 2026-10-17-m17-gxm-spikes.md, "The W clamp and the vanishing
    // ground"). The value is never changed, so it stays 1e-5.
    sceGxmSetTwoSidedEnable(device_.context, SCE_GXM_TWO_SIDED_DISABLED);
    sceGxmSetWClampEnable(device_.context, SCE_GXM_WCLAMP_MODE_ENABLED);
}

void DrawEmitter::note_external_programs(uint32_t vertex_id, uint32_t fragment_id) {
    const uint32_t joint = joint_program_id(vertex_id, fragment_id);
    uniforms_.default_needs_reserve(joint, DefaultValues{}, false, DefaultStage::Vertex);
    uniforms_.default_needs_reserve(joint, DefaultValues{}, false, DefaultStage::Fragment);
}

bool DrawEmitter::inputs_for(const DrawCall& call, KeyId vertex_key, const KeyTable& keys, KeyId& out,
                             std::string& err) {
    const bool nv2a = call.program.vertex == VertexMode::Nv2a;
    if (nv2a && !call.vertex_data) {
        err = "GXM draws: an NV2A draw has no vertex data";
        return false;
    }
    const VertexProgramSnapshot* snapshot = nv2a ? call.vertex_data->shader_snapshot().get() : nullptr;
    const KeyId fixed_key = nv2a ? 0 : vertex_key;
    const auto matches = [&](const InputsMemo& memo) {
        return memo.valid && memo.mode == call.program.vertex && memo.address == snapshot &&
               (snapshot == nullptr || !memo.snapshot.expired()) &&
               memo.fixed_key == fixed_key && memo.layout == call.layout;
    };
    ++inputs_clock_;
    size_t index = last_inputs_;
    if (!matches(inputs_memo_[index])) {
        index = kInputsMemoEntries;
        for (size_t i = 0; i < kInputsMemoEntries; ++i)
            if (matches(inputs_memo_[i])) {
                index = i;
                break;
            }
        if (index == kInputsMemoEntries) {
            VertexInputs inputs;
            std::string reason;
            const bool ok = nv2a ? nv2a_vertex_inputs(call.vertex_data->shader(), call.layout, inputs, reason)
                                 : fixed_vertex_inputs(keys.vertex(vertex_key).fixed, call.layout, inputs, reason);
            if (!ok) {
                err = reason;
                return false;
            }
            index = 0;
            for (size_t i = 1; i < kInputsMemoEntries; ++i)
                if (inputs_memo_[i].last_use < inputs_memo_[index].last_use) index = i;
            InputsMemo& memo = inputs_memo_[index];
            memo.valid = true;
            memo.mode = call.program.vertex;
            memo.layout = call.layout;
            memo.address = snapshot;
            memo.snapshot = nv2a ? call.vertex_data->shader_snapshot() : nullptr;
            memo.fixed_key = fixed_key;
            memo.inputs = programs_.intern_inputs(inputs);
        }
        last_inputs_ = index;
    }
    inputs_memo_[index].last_use = inputs_clock_;
    out = inputs_memo_[index].inputs;
    return true;
}

const uint8_t* DrawEmitter::in_frame_arena(const uint8_t* data, size_t bytes) const {
    // Compared as integers: the run and an arena it is not in are unrelated objects. The run must end inside the
    // arena part of the block; the guard after it takes an overfetch past the arena's last run (M17-D5).
    const uintptr_t start = reinterpret_cast<uintptr_t>(data);
    for (const MappedArena& arena : device_.frame_arenas) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(arena.block.base);
        if (start >= base && start - base <= arena.arena_bytes && bytes <= arena.arena_bytes - (start - base)) return data;
    }
    return nullptr;
}

const uint8_t* DrawEmitter::in_resident(const uint8_t* data, size_t bytes) const {
    const MappedArena& resident = device_.resident;
    if (!resident.block.mapped) return nullptr;
    const uintptr_t start = reinterpret_cast<uintptr_t>(data);
    const uintptr_t base = reinterpret_cast<uintptr_t>(resident.block.base);
    if (start >= base && start - base <= resident.arena_bytes && bytes <= resident.arena_bytes - (start - base)) return data;
    return nullptr;
}

bool DrawEmitter::resident_bounded(const DrawCall& call, const uint8_t* run, size_t count) {
    const uint64_t epoch = resident_epoch();
    // A bound on the memory the verdicts take: a scene draws a few thousand distinct runs.
    constexpr size_t kMaxResidentScans = 16384;
    if (epoch != resident_scans_epoch_ || resident_scans_.size() >= kMaxResidentScans) {
        resident_scans_.clear();
        resident_scans_epoch_ = epoch;
    }
    // The key: the run's address and count, and the layout the scan reads (stride and each attribute's type and
    // offset), mixed by FNV-1a. A collision would reuse another run's verdict, so the stored entry repeats the address.
    uint64_t key = 14695981039346656037ull;
    const auto mix = [&key](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
    mix(reinterpret_cast<uintptr_t>(run));
    mix(count);
    mix(call.layout.stride);
    for (uint8_t i = 0; i < call.layout.count; ++i)
        mix((uint64_t(call.layout.attributes[i].type) << 32) | (uint64_t(call.layout.attributes[i].slot) << 16) |
            call.layout.attributes[i].offset);
    if (const bool* found = resident_scans_.find(key)) return *found;
    const bool bounded = VertexBoundsScan(call.layout).bounded(run, count);
    resident_scans_.emplace(key, bounded);
    return bounded;
}

bool DrawEmitter::culled(const FrameList& frame, const DrawCall& call) {
    if (call.program.vertex != VertexMode::FixedFunction || !call.vertices.resident) return false;
    if (call.prim != Prim::TriangleList && call.prim != Prim::TriangleStrip) return false;
    const uint8_t* run = frame.bytes(call.vertices);
    if (!in_resident(run, call.vertices.size)) return false;
    // A bound on the memory the boxes take, as for the scans: a scene draws a few thousand distinct runs.
    constexpr size_t kMaxCullBoxes = 16384;
    const uint64_t epoch = resident_epoch();
    if (epoch != cull_boxes_epoch_ || cull_boxes_.size() >= kMaxCullBoxes) {
        cull_boxes_.clear();
        cull_boxes_epoch_ = epoch;
    }
    const uint64_t key = uint64_t(reinterpret_cast<uintptr_t>(run)) ^ (uint64_t(call.vertices.size) << 32);
    const CullBox* found = cull_boxes_.find(key);
    if (!found || found->run != run || found->bytes != call.vertices.size) {
        CullBox entry;
        entry.run = run;
        entry.bytes = call.vertices.size;
        entry.known = position_box(run, call.vertices.size, call.layout, entry.box);
        cull_boxes_.erase(key);
        found = cull_boxes_.emplace(key, entry).first;
    }
    return found->known && box_outside_clip(found->box, call.vertex_uniforms.world_view_proj);
}

bool DrawEmitter::copy_run(const FrameList& frame, ArenaRange run, size_t bytes, SlotBlock& out, std::string& err) {
    if (!reserve(bytes, kRunAlignment, out, err)) return false;
    // 64-byte NEON steps: the slot is uncached memory (M17-D5).
    rhi::copy_run(out.data, frame.bytes(run), bytes);
    ++stats_.arena_runs_copied;
    return true;
}

// Whether `call` is an NV2A draw whose bounded-or-strict lowering is still undecided, and its whole run is in the arena.
static bool lowering_pending(const FrameList& frame, const DrawCall& call) {
    return call.program.vertex == VertexMode::Nv2a && call.vertex_data && call.vertex_data->lowering_pending() &&
           call.layout.stride && frame.holds(call.vertices);
}

bool DrawEmitter::place_vertices(const FrameList& frame, const DrawCall& call, size_t bytes, SlotBlock& out,
                                 std::string& err) {
    const uint8_t* run = frame.bytes(call.vertices);
    if (call.vertices.resident && in_resident(run, bytes)) {
        // Spec M18-D4.11: a resident run is drawn where it lies in the mapped guest block, and an undecided draw is
        // decided from the same vertices as below, the scan kept while the bytes cannot change.
        if (lowering_pending(frame, call))
            call.vertex_data->resolve_lowering_proved(resident_bounded(call, run, call.vertices.size / call.layout.stride));
        // Spec M18-D4.13: the GPU reads the guest block (cached main memory) slowly, so the run is drawn from its copy in
        // the CDRAM mirror; without room for a copy yet, in place as before. The pool may be reused once the GPU has
        // passed the last frame that read it (its vertex notification: vertex jobs are what read vertices).
        if (mirror_.attached()) {
            const bool retired =
                !mirror_.ever_used() || !serial_pending(*device_.serials.vertex_word, mirror_.last_use_serial());
            if (const uint8_t* copy = mirror_.place(run, bytes, resident_epoch(), retired)) {
                out.data = const_cast<uint8_t*>(copy);   // mapped READ, like the guest block
                out.slot = SIZE_MAX;
                out.offset = 0;
                ++runs_in_place_;
                ++stats_.resident_runs;
                return true;
            }
        }
        out.data = const_cast<uint8_t*>(run);   // the GPU only reads it (mapped READ)
        out.slot = SIZE_MAX;
        out.offset = 0;
        ++runs_in_place_;
        ++stats_.resident_runs;
        return true;
    }
    if (!in_frame_arena(run, bytes)) return copy_vertices(frame, call, bytes, out, err);
    // Spec M17-D5a: the run is in a frame arena the GPU reads, so the draw reads it there. An undecided draw is decided
    // from the vertices [0, size / stride) of its run, as KeyDeriver::derive would decide it (program_keys.cpp
    // resolve_deferred), scanned where they are: the run is uncached memory, read once.
    if (lowering_pending(frame, call)) {
        const bool bounded = VertexBoundsScan(call.layout).bounded(run, call.vertices.size / call.layout.stride);
        call.vertex_data->resolve_lowering_proved(bounded);
    }
    out.data = const_cast<uint8_t*>(run);   // the GPU only reads it (mapped READ)
    out.slot = SIZE_MAX;                    // in no slot
    out.offset = 0;
    ++runs_in_place_;
    ++stats_.arena_runs_in_place;
    return true;
}

bool DrawEmitter::copy_vertices(const FrameList& frame, const DrawCall& call, size_t bytes, SlotBlock& out,
                                std::string& err) {
    // An NV2A draw whose bounded-or-strict lowering is undecided is decided from the bytes it draws, the vertices
    // [0, size / stride) of its run, exactly as KeyDeriver::derive would decide it (program_keys.cpp resolve_deferred:
    // the same vertices, the same conditions). The proof rides on the copy, so the run is read once.
    if (!lowering_pending(frame, call)) return copy_run(frame, call.vertices, bytes, out, err);
    if (!reserve(bytes, kRunAlignment, out, err)) return false;
    const bool bounded = VertexBoundsScan(call.layout).copy_bounded(
        out.data, frame.bytes(call.vertices), bytes, call.vertices.size / call.layout.stride);
    call.vertex_data->resolve_lowering_proved(bounded);
    ++stats_.arena_runs_copied;
    return true;
}

bool DrawEmitter::write_block(const Block& block, BlockKind kind, const void*& address, std::string& err) {
    address = nullptr;
    if (block.bytes == 0) return true;   // the program reads nothing from this block
    if (block.reuse && last_block_[kind]) {
        address = last_block_[kind];
        return true;
    }
    SlotBlock slot;
    if (!reserve(block.bytes, block.align, slot, err)) return false;
    // copy_block's layout (uniform_plan.h: zero_before zero bytes, the payload, zero_after zero bytes) with the payload
    // in copy_run's 64-byte steps, the cheap way to write the uncached slot. copy_block itself stays a memcpy: it is part
    // of the bank's emitter digest (gxm_build_identity.cmake), and how the slot is written does not change the Cg.
    std::memset(slot.data, 0, block.zero_before);
    rhi::copy_run(slot.data + block.zero_before, block.data, block.data_bytes);
    std::memset(slot.data + block.zero_before + block.data_bytes, 0, block.zero_after);
    last_block_[kind] = slot.data;
    address = slot.data;
    return true;
}

const DrawEmitter::PreparedTexture* DrawEmitter::prepare_texture(const DrawCall& call, int stage, std::string& err) {
    const TextureBinding& binding = call.textures[stage];
    enum Kind : uint64_t { kWhite = 0, kSampled = 1, kTarget = 2 };
    Kind kind = kWhite;
    uint64_t number = 0;
    const void* texels = nullptr;
    const TextureDesc* desc = nullptr;
    TextureDesc scratch;
    ColorTargetView view;

    if (binding.texture == 0) {
        // The stage samples the 1x1 opaque white texel of the constant block (M17-D7).
        scratch = TextureDesc{TextureFormat::RGBA8, 1, 1, 1, TextureUsage::Sampled};
        texels = static_cast<const uint8_t*>(device_.constant_block) + kWhiteTexelOffset;
    } else if (const std::optional<TextureRevision> revision = textures_.note_use(binding.texture, device_.serials.next)) {
        // The scene about to be submitted carries serial `next`: the arena keeps this revision from being written until
        // the notification word reaches it (copy on write, M17-D7).
        kind = kSampled;
        number = revision->number;
        texels = textures_.data(*revision);
        desc = textures_.desc(binding.texture);
    } else if (targets_ && targets_->color_target(binding.texture, view)) {
        kind = kTarget;
        number = view.generation;
        texels = view.pixels;
        scratch = TextureDesc{TextureFormat::RGBA8, view.width, view.height, 1, TextureUsage::ColorTarget};
        desc = &scratch;
    } else {
        err = "GXM draws: texture " + std::to_string(binding.texture) + " is neither in the texture arena nor a colour target";
        return nullptr;
    }

    // The words the key derivation used for this stage (the bank program was built for them).
    const SamplerWords words = draw_sampler_words(call, stage, config_.compat, kind == kWhite ? nullptr : desc);
    const uint64_t memo_key = (uint64_t(kind) << 62) | (number << 24) | pack_words(words);
    if (const PreparedTexture* found = prepared_.find(memo_key)) return found;

    PreparedTexture prepared;
    prepared.id = next_texture_id_++;
    const bool linear = kind == kTarget;
    const TextureDesc& made = kind == kWhite ? scratch : *desc;
    if (linear ? !init_linear_target_texture(view.width, view.height, texels, prepared.texture, err)
               : !init_sampled_texture(made, texels, prepared.texture, err))
        return nullptr;
    if (!apply_words(prepared.texture, words, linear, made.mip_levels, err)) return nullptr;
    return prepared_.emplace(memo_key, prepared).first;
}

bool DrawEmitter::reserve_defaults(const PatchedVertex& vertex, const DrawCall& call, uint32_t joint_id, std::string& err) {
    // The per-draw scalars of an NV2A program (M17-D6): the target and the UV scales change with the draw, the special
    // value is constant. Each is written by name, and only if the compiler kept it.
    struct Entry {
        const SceGxmProgramParameter* parameter;
        const float* values;
    };
    float target[4] = {0, 0, 0, 0};
    const float special[4] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::max()};
    Entry entries[4];
    size_t count = 0;
    float gathered[DefaultValues::kMaxWords];
    size_t words = 0;
    if (call.vertex_data) {
        target[0] = call.vertex_data->width();
        target[1] = call.vertex_data->height();
        target[2] = call.vertex_data->depth_scale();
    }
    const auto add = [&](const SceGxmProgramParameter* parameter, const float* values) {
        if (!parameter) return;
        entries[count++] = Entry{parameter, values};
        std::memcpy(gathered + words, values, 4 * sizeof(float));
        words += 4;
    };
    add(vertex.nv_target, target);
    add(vertex.nv_texture_scale01, &call.vertex_texture_scale[0][0]);   // (u0, v0, u1, v1)
    add(vertex.nv_texture_scale23, &call.vertex_texture_scale[2][0]);   // (u2, v2, u3, v3)
    add(vertex.nv_special, special);

    // Called for every draw and both stages, programs without default uniforms included: the planner must see every
    // program change to know that A, B, A drops A's reservation (uniform_plan.h).
    const bool reserve_vertex = uniforms_.default_needs_reserve(joint_id, DefaultValues::from_floats(gathered, words),
                                                                scene_fresh_, DefaultStage::Vertex);
    uniforms_.default_needs_reserve(joint_id, DefaultValues{}, scene_fresh_, DefaultStage::Fragment);
    scene_fresh_ = false;
    if (!reserve_vertex) return true;

    void* buffer = nullptr;
    if (failed("reserve vertex default uniform buffer", sceGxmReserveVertexDefaultUniformBuffer(device_.context, &buffer), err))
        return false;
    for (size_t i = 0; i < count; ++i)
        if (failed("set default uniform", sceGxmSetUniformDataF(buffer, entries[i].parameter, 0, 4, entries[i].values), err))
            return false;
    return true;
}

bool DrawEmitter::draw(const FrameList& frame, const DrawCall& call, KeyDeriver& deriver, bool depth_attachment,
                       std::string& err) {
    if (!frame_open_) {
        err = "GXM draws: a draw outside a frame";
        return false;
    }
    // Spec M18-D4.19: a draw that shows no pixel costs nothing more: no keys, programs, uniforms, textures or GPU work.
    if (culled(frame, call)) {
        ++stats_.culled_draws;
        return true;
    }
    const GeometryPlan plan = plan_geometry(call);
    const bool indexed = call.indices.size != 0;
    if (!plan.splits.empty() && indexed) {
        // libgxm: 16-bit index values must be lower than 64000 (VitaSDK psp2/gxm.h:931; geometry_plan.h). Checked
        // before anything is written for the draw.
        uint32_t offending = 0;
        if (!indices_within_limit(frame, call, &offending)) {
            err = "GXM draws: an index of " + std::to_string(offending) + " is not below " +
                  std::to_string(kMaxIndexedVertices) + ", the most a 16-bit GXM index may name";
            return false;
        }
    }

    // ---- the vertex run first, so a deferred lowering is decided from the bytes it draws (K1, M17-D5a) ----
    SlotBlock vertices;
    if (!plan.splits.empty()) {
        size_t vertex_bytes = call.vertices.size;
        // A non-indexed draw reads vertices [first, first + count) only; an indexed draw may name any vertex of its run.
        if (!indexed)
            vertex_bytes = std::min(vertex_bytes, (size_t(call.first) + call.count) * call.layout.stride);
        if (!place_vertices(frame, call, vertex_bytes, vertices, err)) return false;
    }

    // ---- keys and programs ----
    const DrawKeyIds keys = deriver.derive_ids(frame, call, config_.compat);
    const KeyTable& table = deriver.table();
    const FragmentProgramKey& fragment_key = table.fragment(keys.fragment);
    // M17-D20: counted once per draw, before a program is chosen.
    opaque_.note(opaque_certificate_held(call, fragment_key));
    stats_.opaque_alpha_draws = opaque_.certified();

    KeyId inputs = 0;
    if (!inputs_for(call, keys.vertex, table, inputs, err)) return false;
    DrawPrograms programs;
    if (!programs_.resolve(keys, inputs, effective_blend(call.pipeline), programs, err)) return false;
    // Spec M18-D4.14, D4.15: a draw whose fragment work changes nothing runs with the fragment program disabled, and binds
    // one that never discards (program_cache_vita.h fragment_free). Decided once here; set_raster_fields is told.
    const bool fragment_free = fragment_work_unobservable(call);
    if (fragment_free && !programs_.fragment_free(effective_blend(call.pipeline), programs, err)) return false;

    if (plan.splits.empty()) return true;   // too few vertices for the primitive: nothing to draw
    if (plan.was_split()) ++stats_.split_draws;

    // ---- the rest of the data the draw reads, written before the draw (M17-D5) ----
    SlotBlock index_run;
    const uint8_t* index_base = nullptr;
    switch (plan.source) {
        case IndexSource::ArenaIndices: {
            // Index values are relative to the start of the vertex run; `first` is the first index of the draw. In a
            // frame arena the GPU reads them where they are (2-byte aligned: the run starts on a 4-byte boundary,
            // spec M17-D5a); otherwise they are copied into the slot.
            const ArenaRange run{call.indices.offset + call.first * 2u, uint32_t(plan.arena_index_bytes)};
            if (const uint8_t* in_place = in_frame_arena(frame.arena().data() + run.offset, plan.arena_index_bytes)) {
                index_base = in_place;
                ++runs_in_place_;
                ++stats_.arena_runs_in_place;
                break;
            }
            if (!copy_run(frame, run, plan.arena_index_bytes, index_run, err)) return false;
            index_base = index_run.data;
            break;
        }
        case IndexSource::Generated:
            if (!reserve(plan.generated_index_bytes, kRunAlignment, index_run, err)) return false;
            write_generated_indices(frame, call, plan, index_run.data);
            index_base = index_run.data;
            break;
        case IndexSource::StaticSequential:
            index_base = static_cast<const uint8_t*>(device_.sequential_indices.base);
            break;
    }

    // A frame that moved into another slot cannot reuse a block written in the first (uniform_plan.h).
    if (slot_changed_) {
        uniforms_.restart_reuse();
        std::fill(std::begin(last_block_), std::end(last_block_), nullptr);
        slot_changed_ = false;
    }
    const void* vertex_buffer = nullptr;
    const void* fragment_buffer = nullptr;
    if (call.program.vertex == VertexMode::Nv2a) {
        // The layout follows the program bound: a bounded key's strict fallback reads the unpadded block (M17-D11).
        if (!write_block(uniforms_.nv2a_constants(*call.vertex_data, programs.vertex->bounded_nv2a), kNv2aBlock,
                         vertex_buffer, err))
            return false;
    } else if (call.program.vertex == VertexMode::FixedFunction) {
        if (!write_block(uniforms_.fixed_block(call.vertex_uniforms), kFixedBlock, vertex_buffer, err)) return false;
    }
    // The magenta miss program reads no uniform block and samples nothing.
    if (!programs.magenta && !write_block(uniforms_.fragment_block(fragment_key, call), kFragmentBlock, fragment_buffer, err))
        return false;

    // ---- the state the draw wants ----
    BoundState wanted;
    Bindings bindings;
    wanted.vertex_program = programs.vertex->id;
    bindings.vertex_program = programs.vertex->program;
    wanted.fragment_program = programs.fragment->id;
    bindings.fragment_program = programs.fragment->program;
    if (programs.vertex->stream_count > 1) {
        // The constant block is stream 1, set once and left alone (stream state is sticky).
        wanted.stream_base[1] = address_of(device_.constant_block);
        bindings.streams[1] = device_.constant_block;
    }
    if (vertex_buffer) {
        wanted.vertex_buffer[0] = address_of(vertex_buffer);
        bindings.vertex_buffer[0] = vertex_buffer;
    }
    if (fragment_buffer) {
        wanted.fragment_buffer[0] = address_of(fragment_buffer);
        bindings.fragment_buffer[0] = fragment_buffer;
    }
    if (!programs.magenta) {
        for (int stage = 0; stage < 4; ++stage) {
            if (!program_reads_texture(call.program, stage)) continue;
            const PreparedTexture* texture = prepare_texture(call, stage, err);
            if (!texture) return false;
            wanted.texture[stage] = texture->id;
            bindings.textures[stage] = &texture->texture;
        }
    }
    // NV2A draws use the full target and the window-to-clip tail does the rest (M17-D4); the others their own viewport,
    // whose origin compat truncates as GLES2 does (state_shadow.h draw_viewport).
    set_raster_fields(wanted, call, draw_viewport(call, config_.compat), depth_attachment, fragment_free);
    if (!wanted.fragment_enabled) {   // spec M18-D4.14, D4.15
        ++stats_.fragment_free_draws;
        if (call.program.alpha_test != CompareFunc::Always) ++stats_.alpha_certified_draws;
    }

    // ---- one sceGxmDraw per piece ----
    const uint32_t joint_id = joint_program_id(programs.vertex->id, programs.fragment->id);
    for (const Split& piece : plan.splits) {
        // The run's place (its frame arena, or the slot) + (first + first_vertex) x stride.
        const uint8_t* stream = vertices.data + piece.stream_offset;
        wanted.stream_base[0] = address_of(stream);
        bindings.streams[0] = stream;
        const Delta delta = shadow_.diff(wanted);
        if (!delta.empty()) {
            if (!emit_delta(device_.context, delta, bindings, err)) return false;
            shadow_.apply(delta);
        }
        if (!reserve_defaults(*programs.vertex, call, joint_id, err)) return false;

        const uint8_t* indices = index_base + size_t(piece.first_index) * 2;
        if (failed("draw", sceGxmDraw(device_.context, static_cast<SceGxmPrimitiveType>(plan.prim), SCE_GXM_INDEX_FORMAT_U16,
                                      indices, piece.index_count), err))
            return false;
    }
    return true;
}

}  // namespace rhi::gxm::m17::vita
