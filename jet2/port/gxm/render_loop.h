// The render thread's loop: play records; while there are none, report the frames the GPU finishes; only then sleep.
//
// The device may be asleep waiting for a presented frame's completion while the ring is empty (gpu_progress.h), so this
// thread must not sleep on the ring before every presented frame is complete. It polls, with a short nap, instead of
// blocking on the notification: a blocked thread would leave new records waiting for the whole frame.
#pragma once

#include <atomic>

#include "decode.h"
#include "gxm_sink.h"
#include "ring.h"

namespace jet2::gxm {

enum class Turn {
    Played,   // a record was played
    Nap,      // the ring is empty and a presented frame is not yet complete: wait a little and turn again
    Sleep,    // nothing to do until the ring has records
};

Turn render_turn(Player& player, GxmSink& sink);

// Turns until the shutdown record. nap(context) sleeps about 200 microseconds.
// `halt` (may be null) ends the loop between two turns, without the shutdown record; wake the ring after setting it.
void render_loop(Player& player, Ring& ring, GxmSink& sink, void (*nap)(void* context), void* nap_context,
                 const std::atomic<bool>* halt = nullptr);

}  // namespace jet2::gxm
