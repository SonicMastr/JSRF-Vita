// The split entries of resources (spec M30 section 11): names the game calls that answer on the game thread and wait
// for the device thread only where their decision says. check mode runs Jet2's function as well and compares the
// answers (spec M30-D16).
//
// `return jet2dev_...;` in a void function makes the call and returns.
#include <stdint.h>
#include <string.h>

#include "buffers.h"
#include "device_layer.h"
#include "device_side.h"
#include "engine.h"
#include "entry_points.h"
#include "records.h"
#include "recording.h"
#include "waiting_names.h"

using namespace jet2::calls;

namespace {

// ---- reference counts (spec M30-D14) --------------------------------------------------------------------------------

// The count in an XResource's Common (Jet2 host/xd3d.h XCOMMON_REFCOUNT; sizes.h). Only the game thread changes it.
uint32_t resource_common(const void* resource) {
    uint32_t common;
    memcpy(&common, static_cast<const uint8_t*>(resource) + kResourceCommonOffset, sizeof common);
    return common;
}

uint32_t resource_references(const void* resource) { return resource_common(resource) & kCommonRefcountMask; }

// Whether a vertex buffer's memory is its own: CreateVertexBuffer's is. A header the game filled in names a part of
// memory that other headers may name too.
bool owns_its_memory(const void* buffer) { return (resource_common(buffer) & kCommonCreated) != 0; }

// Takes one reference off a resource that has others left, which is all Jet2's Release does then. Answers the new
// count.
uint32_t drop_reference(void* resource) {
    uint32_t common;
    uint8_t* const at = static_cast<uint8_t*>(resource) + kResourceCommonOffset;
    memcpy(&common, at, sizeof common);
    common--;
    memcpy(at, &common, sizeof common);
    return common & kCommonRefcountMask;
}

// A resource whose last reference went: what the table knew of its memory is gone, and stream 0's copy with it. A new
// buffer at the same address starts with no facts (spec M30-D13).
void forget_resource(const void* resource, uint32_t memory) {
    vertex_buffers().forget(memory);
    GameCopies& copies = game_copies();
    if (copies.stream_buffer == resource) copies.stream_buffer = nullptr;
    if (!copies.stream_buffer || copies.stream_data == memory) copies.stream_facts = nullptr;
}

// Drops the device's reference to a target that SetRenderTarget replaced, once the new pair is recorded. With others
// left it is a subtraction. The last one destroys the surface. A level of a texture that has other references is a
// header alone, which every change of target to a texture makes: the game thread drops the texture's reference, and the
// device thread deletes the header after the records that name it. Any other surface owns memory that an unplayed draw
// may use, so its release waits for the device thread and is Jet2's.
void drop_replaced_target(void* old) {
    if (!old) return;
    if (resource_references(old) > 1) {
        drop_reference(old);
        return;
    }
    if (void* const texture = jet2game_take_parent(old)) {
        drop_reference(texture);
        if (!recorded(ReleaseSurface{{}, old})) jet2dev_D3DResource_Release(old);
        return;
    }
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_SetRenderTarget);
    jet2dev_D3DResource_Release(old);
}

// ---- the bars (spec M30-D15) ----------------------------------------------------------------------------------------

// Whether the bound target is wide, from the game thread's copy of it (jet2game_bar, in Jet2's file).
float bar(const char* name, int hud, float (*jet2s)()) {
    if (!on_game_thread(name) || mode() == Mode::Inline) return jet2s();
    if (mode() == Mode::Thread) return jet2game_bar(game_copies().colour, hud);
    const float answer = jet2s();
    if (jet2game_bar(game_copies().colour, hud) != answer) count_answer_differing();
    return answer;
}

}  // namespace

extern "C" {

// Spec M30-D13. A buffer the game writes again after drawing from it is dynamic, and one no draw has named is read by
// nobody: the answer of Jet2's function is the buffer's Data plus the offset, so the game gets it at once. The replay
// makes the call for the device layer's note that this memory is written, in call order.
void D3DVertexBuffer_Lock(void* buffer, uint32_t offset, uint32_t flags_a, uint8_t** data, uint32_t flags_b) {
    if (!on_game_thread("D3DVertexBuffer_Lock") || mode() == Mode::Inline)
        return jet2dev_D3DVertexBuffer_Lock(buffer, offset, flags_a, data, flags_b);
    const uint32_t memory = resource_data(buffer);
    BufferFacts& facts = *vertex_buffers().facts(memory);
    if (!vertex_buffers().lock_needs_no_wait(facts, owns_its_memory(buffer))) {
        jet2_calls_enter_waiting(JET2_WAITING_D3DVertexBuffer_Lock);
        jet2dev_D3DVertexBuffer_Lock(buffer, offset, flags_a, data, flags_b);
        vertex_buffers().locked_after_wait(facts);
        return;
    }
    count_dynamic_lock();
    uint8_t* const answer = resource_memory(memory) + offset;
    if (mode() == Mode::Check) {
        jet2dev_D3DVertexBuffer_Lock(buffer, offset, flags_a, data, flags_b);
        if (*data != answer) count_answer_differing();
        return;
    }
    if (!recorded(LockVertexBuffer{{}, buffer, offset})) {
        uint8_t* unused;
        jet2dev_D3DVertexBuffer_Lock(buffer, offset, 0, &unused, 0);
    }
    *data = answer;
}

// Spec M30-D14. A release that leaves references changes a count and nothing else. The last one, and a release of
// nothing, destroys or reads what the device thread may still use: it waits and is Jet2's.
uint32_t D3DResource_Release(void* resource) {
    if (!on_game_thread("D3DResource_Release") || mode() == Mode::Inline) {
        const uint32_t answer = jet2dev_D3DResource_Release(resource);
        buffers_changed();   // the last one frees a buffer, whose address another may get
        return answer;
    }
    if (resource && resource_references(resource) > 1) {
        if (mode() == Mode::Thread) return drop_reference(resource);
        const uint32_t expected = resource_references(resource) - 1;
        const uint32_t answer = jet2dev_D3DResource_Release(resource);
        if (answer != expected) count_answer_differing();
        return answer;
    }
    const uint32_t memory = resource ? resource_data(resource) : 0;   // before Jet2's function frees the header
    jet2_calls_enter_waiting(JET2_WAITING_D3DResource_Release);
    const uint32_t answer = jet2dev_D3DResource_Release(resource);
    if (resource) forget_resource(resource, memory);
    return answer;
}

// Spec M30-D14. The game thread takes the new targets' references, records the pair and drops the old ones'; the
// replay binds them. Jet2 keeps the colour target for a null one, and takes a null depth target.
void D3DDevice_SetRenderTarget(void* colour, void* depth) {
    GameCopies& copies = game_copies();
    if (!on_game_thread("D3DDevice_SetRenderTarget") || mode() == Mode::Inline) {
        jet2dev_D3DDevice_SetRenderTarget(colour, depth);
        jet2dev_bound_targets(&copies.colour, &copies.depth);
        return;
    }
    void* const old_colour = copies.colour;
    void* const old_depth = copies.depth;
    void* const new_colour = colour ? colour : old_colour;
    if (mode() == Mode::Check) {
        sync_point();
        jet2dev_D3DDevice_SetRenderTarget(colour, depth);
        jet2dev_bound_targets(&copies.colour, &copies.depth);
        if (copies.colour != new_colour || copies.depth != depth) count_answer_differing();
        return;
    }
    if (new_colour != old_colour) D3DResource_AddRef(new_colour);
    if (depth && depth != old_depth) D3DResource_AddRef(depth);
    copies.colour = new_colour;
    copies.depth = depth;
    if (!recorded(BindTargets{{}, new_colour, depth})) jet2dev_bind_targets(new_colour, depth);
    if (new_colour != old_colour) drop_replaced_target(old_colour);
    if (depth != old_depth) drop_replaced_target(old_depth);
}

float HostWindowBar(void) { return bar("HostWindowBar", 0, jet2dev_HostWindowBar); }

float HostHudBar(void) { return bar("HostHudBar", 1, jet2dev_HostHudBar); }

}  // extern "C"
