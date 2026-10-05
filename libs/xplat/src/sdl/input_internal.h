#pragma once
// The input section's hooks into the event pump (spec M4a-D7): xplat_pump_events (window.cpp) passes every event to
// input_handle_event, then calls input_publish once the queue is empty. Both do nothing before xplat_input_init.
#include <SDL3/SDL_events.h>

namespace xplat_sdl {

void input_handle_event(const SDL_Event& event);
void input_publish();

}  // namespace xplat_sdl
