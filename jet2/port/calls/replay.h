// The device layer's side (spec M30-D3, D6): playing a record, what has been played of the draw's action and of the
// game's ticks, and the caller of the draw being made.
#pragma once

#include <stdint.h>

#include "records.h"

namespace jet2::calls {

// Makes the call one record of the ring holds (the device thread).
void play(const RecordHeader& record);

// The draw's action as the device layer is to see it (jet2dev_HostCurrentDrawAction).
void play_context(int32_t action, void* vtable, void* object);
// The game's ticks as the device thread sees them (spec M30-D19), and the value it sees.
void play_ticks(uint32_t ticks);
uint32_t played_ticks();
// No action, no draw and no ticks, as the engine starts.
void reset_played();

// While one lives, the draw being made (played from the ring, or made at once) has this caller.
class PlayedDraw {
public:
    explicit PlayedDraw(void* caller);
    ~PlayedDraw();
    PlayedDraw(const PlayedDraw&) = delete;
    PlayedDraw& operator=(const PlayedDraw&) = delete;
};
void* played_caller();   // null when no draw is being made
uint32_t played_draws();   // counts the PlayedDraws, so that each draw has its own number

}  // namespace jet2::calls
