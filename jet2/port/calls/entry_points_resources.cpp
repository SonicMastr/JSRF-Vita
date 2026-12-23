// The split entries of resources (spec M30 section 11): names the game calls that answer on the game thread and wait
// for the device thread only where their decision says. check mode runs Jet2's function as well and compares the
// answers (spec M30-D16).
//
// `return jet2dev_...;` in a void function makes the call and returns.
#include <stdint.h>

#include "buffers.h"
#include "device_layer.h"
#include "device_side.h"
#include "engine.h"
#include "entry_points.h"
#include "records.h"
#include "recording.h"
#include "waiting_names.h"

using namespace jet2::calls;

extern "C" {

// Spec M30-D13. A buffer the game writes again after drawing from it is dynamic: the answer of Jet2's function is the
// buffer's Data plus the offset, so the game gets it at once. The replay makes the call for the device layer's note
// that this memory is written, in call order.
void D3DVertexBuffer_Lock(void* buffer, uint32_t offset, uint32_t flags_a, uint8_t** data, uint32_t flags_b) {
    if (!on_game_thread("D3DVertexBuffer_Lock") || mode() == Mode::Inline)
        return jet2dev_D3DVertexBuffer_Lock(buffer, offset, flags_a, data, flags_b);
    const uint32_t memory = resource_data(buffer);
    BufferFacts& facts = *vertex_buffers().facts(memory);
    if (!vertex_buffers().lock_is_dynamic(facts)) {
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

}  // extern "C"
