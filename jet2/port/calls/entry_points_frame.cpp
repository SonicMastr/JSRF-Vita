// The frame's split entries (spec M30 section 12): D3DDevice_Swap, which leaves the frame in flight, and HostSkipDraw,
// which is the game thread's own.
//
// `return jet2dev_...;` in a void function makes the call and returns.
#include <stdint.h>

#include "device_layer.h"
#include "device_side.h"
#include "engine.h"
#include "entry_points.h"
#include "records.h"
#include "recording.h"
#include "waiting_names.h"

using namespace jet2::calls;

extern "C" {

// Spec M30-D20. In flight, the device thread plays the device part of Present, frame N's, while the game thread goes on
// with the game part and frame N+1. The waits: none, unless the frame before this one is still being played.
void D3DDevice_Swap(uint32_t flags) {
    if (is_game_thread() && mode() == Mode::Check) {
        // as inline, but what this frame read is looked at again only at the next Swap (spec M30-D22)
        enter_waiting_unchecked(JET2_WAITING_D3DDevice_Swap);
        jet2dev_D3DDevice_Swap(flags);
        if (flags != 2) end_frame_of_reads();
        return;
    }
    if (!is_game_thread() || !frames_in_flight()) {
        jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);   // off the game thread it only logs
        return jet2dev_D3DDevice_Swap(flags);
    }
    if (flags == 2) return;   // Jet2's presents nothing then
    sync_point();
    recorded_state.forget();   // the game's part of Present is the device layer's code on this thread
    held_constants.forget();
    recorded(PresentFrame{});
    jet2dev_present(JET2_PRESENT_GAME);   // its first line is the phase's begin mark
    int menu = 0, stage = 0;
    jet2game_frame_flags(&menu, &stage);
    // after the frame's end in the ring, so that only the next frame's draws see them (spec M30-D19)
    recorded(FrameFlags{{}, static_cast<uint8_t>(menu != 0), static_cast<uint8_t>(stage != 0), 0});
    frame_end();   // the calls line: the device part's own call of it, on the device thread, does nothing
    end_device_frame();
    jet2_phase_present_end();   // the game part never reaches Present's
}

// Spec M30-D21. The pacing and the ticks are the game thread's, so thread mode makes the call at once, but a new tick
// rate changes what the device thread reads (g_options.logic): that waits for every record first.
int HostSkipDraw(void) {
    if (!is_game_thread() || mode() != Mode::Thread) {
        // Jet2's function at once; check mode does not look at its reads here, since thread mode does not wait here
        enter_waiting_unchecked(JET2_WAITING_HostSkipDraw);
        return jet2dev_HostSkipDraw();
    }
    if (jet2game_tick_rate_pending()) wait_counted_as(JET2_WAITING_HostSkipDraw);
    return jet2dev_HostSkipDraw();
}

}  // extern "C"
